"""Audit selected highlights using the packaged CLI, paired Meridian frames and PQ TIFF16."""
import argparse
import json
from pathlib import Path
import subprocess
import sys

import cv2
import numpy as np
import OpenEXR

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import step16_source_curve as sd
import step10_baselines as s10

Y2020 = np.array([0.2627, 0.6780, 0.0593])
SETTINGS = {"fill": ("", {}), "off": ("-off", {"clip_fill": False}),
            "x1.5": ("-x1.5", {"highlight_detail": 1.5}), "x2.0": ("-x2.0", {"highlight_detail": 2.0})}
CLIPS = ["fire", "testwindow", "Porch", "09V"]


def measure_pq(folder):
    path, = folder.rglob("*.tif")
    data = cv2.imread(str(path), cv2.IMREAD_UNCHANGED)
    if data.dtype != np.uint16:
        raise ValueError("Expected 16-bit PQ TIFF")
    v = (data[..., ::-1].astype(float) / 65535) ** (32 / 2523)
    rgb = 10000 * (np.maximum(v - 3424 / 4096, 0) / (2413 / 128 - 2392 / 128 * v)) ** (16384 / 2610)
    y = rgb @ Y2020
    return y, dict(peak_y=float(y.max()), peak_channel=float(rgb.max()), p999_y=float(np.percentile(y, 99.9)),
                   channels_at_1000=int((rgb.max(2) >= 999.9).sum()), white_at_1000=int((rgb.min(2) >= 999.9).sum()))


def analytic_y(path):
    with OpenEXR.File(str(path)) as exr:
        rgb = exr.channels()["RGB"].pixels.astype(float)
    # Relative luminance from the AP0 primary chromaticities, D60 white.
    return rgb @ np.array([0.34396645, 0.72816610, -0.07213255])


def detail(y):
    # Relative detail in stops, using the same sampling scale in every image.
    log = np.log2(np.maximum(y, 1e-7))
    return log - cv2.GaussianBlur(log, (7, 7), 1.0)


def edge_score(y, truth, mask):
    # Sample only adjacent pairs within the selected highlight, including thin regions.
    pairs = []
    for axis in (0, 1):
        take = np.take(mask, range(1, mask.shape[axis]), axis=axis) & np.take(mask, range(mask.shape[axis]-1), axis=axis)
        pairs.append(np.stack([np.diff(np.log2(np.maximum(a, 1e-7)), axis=axis)[take] for a in (y, truth)]))
    pred, ref = np.concatenate(pairs, axis=1)
    strong = np.abs(ref) >= 0.05
    flat = np.abs(ref) <= 0.005
    # Require the same direction and at least half the reference contrast.
    retained = strong & (pred * np.sign(ref) >= np.abs(ref) * 0.5)
    return dict(pairs=int(ref.size), strong=int(strong.sum()), retained=int(retained.sum()),
                flat=int(flat.sum()), false_edges=int((flat & (np.abs(pred) >= 0.05)).sum()),
                error_sum=float(abs(pred-ref).sum()))


def score(y, truth, codes):
    gain = s10.fit(y, truth, codes.max(2))
    rows = {}
    for name, mask in (("white", codes.min(2) >= 254/255),
                       ("near", (codes.min(2) >= 230/255) & (codes.min(2) < 254/255))):
        inner = cv2.erode(mask.astype("uint8"), np.ones((7, 7), "uint8")).astype(bool)
        row = dict(pixels=int(mask.sum()), interior=int(inner.sum()), edges=edge_score(y, truth, mask))
        row["midtones_available"] = gain is not None
        if mask.any() and gain is not None:
            ev = np.log2(np.maximum(y[mask] * gain, 1e-7) / np.maximum(truth[mask], 1e-7))
            row.update(median_ev=float(np.median(ev)), median_abs_ev=float(np.median(abs(ev))))
        if inner.sum() >= 100:
            a, b = detail(y)[inner], detail(truth)[inner]
            row.update(detail_sd=float(a.std()), reference_sd=float(b.std()),
                       correlation=float(np.corrcoef(a, b)[0, 1]) if min(a.std(), b.std()) > 1e-4 else None,
                       detail_rmse=float(np.sqrt(np.mean((a-b)**2))))
        rows[name] = row
    return rows


def select_pairs():
    items = json.loads(Path("configs/compare_set_step10.json").read_text())["items"]
    out = []
    for curve in ("aces2", "clip"):
        pool = [i for i in items if i["kind"] == "meridian" and i["sdr_curve"] == curve]
        shots = set()
        for i in sorted(pool, key=lambda r: -np.mean(cv2.imread(r["sdr_path"]).min(2) >= 240)):
            if i["shot"] not in shots:
                shots.add(i["shot"])
                out.append(i)
            if len(shots) == 3:
                break
    return out


def render(cli, root, video):
    root.mkdir(parents=True, exist_ok=False)
    pairs = select_pairs()
    (root / "pairs.json").write_text(json.dumps(pairs, indent=2))

    def run(name, *args):
        with (root / (name + ".log")).open("w") as log:
            subprocess.run([cli, *args], stdout=log, stderr=subprocess.STDOUT, check=True)

    def pq(name, source, *args):
        run(name, "aces-v2", "dist/models/RUDRA_ACES_2", source, *args, "--out", root / name,
            "--device", "cpu", "--runtime", "onnxruntime", "--exr", "none", "--log", "pq1000",
            "--log-format", "tiff16", "--name", name)

    for name in CLIPS:
        pq(name, video / (name + ".mp4"), "--frame", "48")
    for item in pairs:
        name, source = item["asset_id"][:7], item["sdr_path"]
        pq(name, source)
        for suffix, params in SETTINGS.values():
            run(name + suffix + "-analytic", "master", "analytic", source, "--out",
                root / (name + suffix + ".exr"), "--params", json.dumps(params))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--render", type=Path, help="Path to rudra-native.exe for a new run")
    parser.add_argument("--video", type=Path, default=Path("D:/video"))
    args = parser.parse_args()
    root = args.root
    if args.render:
        render(args.render, root, args.video)
    result = {}
    for name in CLIPS:
        y, stats = measure_pq(root / name)
        raw = subprocess.check_output(["ffmpeg", "-v", "error", "-i", str(args.video / (name + ".mp4")),
            "-vf", r"select=eq(n\,48),zscale=matrixin=709:rangein=limited:matrix=gbr:range=full,format=gbrp16le,format=rgb48le",
            "-frames:v", "1", "-f", "rawvideo", "-"])
        src = np.frombuffer(raw, "<u2").reshape(*y.shape, 3)
        white = src.min(2) >= 254 * 257
        stats.update(source_white=int(white.sum()), source_channel=int((src.max(2) >= 254 * 257).sum()))
        result[name] = stats
    for item in json.loads((root / "pairs.json").read_text()):
        name = item["asset_id"][:7]
        codes, rgb = sd.read_frame(item["sdr_path"], item["hdr_path"], "2020", 1280)
        truth = rgb @ Y2020
        pq, stats = measure_pq(root / name)
        result[name] = dict(curve=item["sdr_curve"], pq=stats, aces=score(pq, truth, codes))
        for key, (suffix, params) in SETTINGS.items():
            path = root / (name + suffix + ".exr")
            meta = json.loads(path.with_suffix(".json").read_text())
            assert meta["container"].endswith("(AP0)") and meta["clip_fill"].startswith("off" if key == "off" else "on")
            if "highlight_detail" in params:
                assert f"x{params['highlight_detail']:.2f}" in meta["clip_fill"]
            result[name][key] = score(analytic_y(path), truth, codes)
    totals = {}
    for mask in ("white", "near"):
        totals[mask] = {}
        for route in (*SETTINGS, "aces"):
            rows = [s[route][mask]["edges"] for s in result.values() if "aces" in s]
            sums = {key: sum(row[key] for row in rows) for key in rows[0]}
            totals[mask][route] = sums
            print(mask, route, sums["retained"], "/", sums["strong"], "flat changes",
                  sums["false_edges"], "/", sums["flat"], "MAE", round(sums["error_sum"] / sums["pairs"], 5))
    (root / "totals.json").write_text(json.dumps(totals, indent=2, allow_nan=False))
    (root / "scores.json").write_text(json.dumps(result, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
