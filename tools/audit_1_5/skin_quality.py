"""Measure the native analytic master on visually checked Meridian cheek patches."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np
import OpenEXR

from highlight_quality import sd, s10
import step14_highlight_colour as colour

# Full precision for measuring changes after primary conversion.
Y2020 = np.array([0.2627002120112671, 0.6779980715188708, 0.059301716469862])
M709_2020 = np.array([[0.6274038959, 0.3292830384, 0.0433130657],
                     [0.0690972894, 0.9195403951, 0.0113623156],
                     [0.0163914389, 0.0880133079, 0.8955952532]])

# (asset prefix, center x, center y, radius) in the frozen 1280 x 720 SDRs.
PATCHES = [
    ("0000506", 738, 305, 18), ("0000485", 724, 271, 15),
    ("0000531", 715, 317, 14), ("0000527", 715, 320, 15),
    ("0000526", 709, 329, 12), ("0000525", 722, 310, 13),
    ("0000521", 705, 303, 12), ("0000510", 709, 321, 13),
    ("0000303", 520, 253, 10), ("0000268", 836, 245, 10),
    ("0000816", 637, 267, 9), ("0001151", 422, 278, 10),
]
OPTIONS = {"default": {}, "sdr_chroma": {"shoulder_sdr_chroma": True}, "no_carry": {"carry_chroma": False},
           "no_guard": {"shoulder_hue_keep": False}}


def items():
    data = json.loads(Path("configs/compare_set_step10.json").read_text())["items"]
    for name, x, y, radius in PATCHES:
        item, = [i for i in data if i["kind"] == "meridian" and i["asset_id"].startswith(name + "_")]
        yield name, item, (slice(y-radius, y+radius), slice(x-radius, x+radius))


def render(cli, folder, item, params):
    path = folder / "sample.exr"
    subprocess.run([cli, "master", "analytic", item["sdr_path"], "--out", path, "--params",
                    json.dumps({"container": "linear", "exr_half": False, "source_curve": "bt1886_shoulder", **params})], check=True, stdout=subprocess.DEVNULL)
    meta = json.loads(path.with_suffix(".json").read_text())
    if meta.get("source_curve") != "bt1886_shoulder" or "2020" not in meta["container"]:
        raise ValueError(meta["container"])
    if meta.get("shoulder_sdr_chroma", False) != params.get("shoulder_sdr_chroma", False):
        raise ValueError("Chroma setting missing from sidecar")
    with OpenEXR.File(str(path)) as f:
        rgb = f.channels()["RGB"].pixels.astype(np.float64)
    if not np.isfinite(rgb).all() or rgb.shape != (720, 1280, 3):
        raise ValueError("Invalid linear Rec.2020 master")
    return rgb


def chroma(rgb):
    ab = colour.ictcp(rgb)[..., 1:] * np.array([360., 720.])
    return ab[..., 0] + 1j * ab[..., 1]


def errors(pred, ref):
    # Neutralize luminance differences before isolating hue and chroma.
    yp, yr = pred @ Y2020, ref @ Y2020
    valid = (yr > 0.1) & (yp > 0)
    if not valid.any():
        return {"pixels": 0}
    p, r = pred[valid], ref[valid]
    ratio = yp[valid] / yr[valid]
    a, b = chroma(p / ratio[:, None]), chroma(r)
    stable = (abs(a) >= 3) & (abs(b) >= 3)
    row = dict(pixels=int(valid.sum()), ev=float(np.median(np.log2(ratio))),
               colour=float(np.median(abs(a-b))), p95=float(np.percentile(abs(a-b), 95)),
               hue_pixels=int(stable.sum()))
    if stable.any():
        angle = np.angle(a[stable] * b[stable].conj(), deg=True)
        row.update(hue_abs=float(np.median(abs(angle))), hue_signed=float(np.median(angle)),
                   chroma_pct=float(100 * np.median(abs(a[stable])/abs(b[stable])-1)))
    return row


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    args.folder.mkdir(exist_ok=True, parents=True)
    results = {}
    for name, item, patch in items():
        codes, truth = sd.read_frame(item["sdr_path"], item["hdr_path"], "2020", 1280)
        source = (codes.astype(float)**2.4 @ M709_2020.T) * 203
        row = {"curve": item["sdr_curve"], "shot": item["shot"],
               "input_gap": errors(source[patch], truth[patch])}
        row["input_gap"].pop("ev", None)
        results[name] = row
        for route, opts in OPTIONS.items():
            with tempfile.TemporaryDirectory() as tmp:
                rgb = render(args.cli, Path(tmp), item, opts)
            gain = s10.fit(rgb @ Y2020, truth @ Y2020, codes.max(2))
            bright = codes.max(2) > 165/255
            result = {"fit": gain, "bright": errors(rgb[bright]*203, source[bright]),
                      "source": errors(rgb[patch]*203, source[patch]),
                      "truth": errors(rgb[patch]*(gain or 1), truth[patch]),
                      "scene": errors(rgb[::4, ::4]*(gain or 1), truth[::4, ::4])}
            if route == "default":
                baseline = rgb @ Y2020
            elif route == "sdr_chroma":
                delta = np.log2(np.maximum(rgb @ Y2020, 1e-7) / np.maximum(baseline, 1e-7))
                result["patch_ev_change"] = float(np.median(delta[patch]))
                result["max_ev_change"] = float(abs(delta).max())
                result["max_ev_above_0_1_nit"] = float(abs(delta[baseline * 203 >= 0.1]).max())
            if gain is None:
                for tag in ("truth", "scene"):
                    result[tag].pop("ev", None)
            row[route] = result
        print(name, row["curve"], row["sdr_chroma"]["max_ev_above_0_1_nit"], flush=True)
    (args.folder / "scores.json").write_text(json.dumps(results, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
