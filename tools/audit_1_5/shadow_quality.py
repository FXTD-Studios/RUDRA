"""Compare analytic shadow cleanup on fixed ramps and the twelve Meridian shots."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import cv2
import numpy as np
import OpenEXR
from skin_quality import items, Y2020, sd, s10

MODES = {"default": {}, "protected": {"protect_black": True}, "off": {"clean_skies": False}}


def master(cli, folder, src, mode, depth=8):
    out = folder / "shadow.exr"
    params = dict(source_curve="bt1886_shoulder", exr_half=False, container="linear", **MODES[mode])
    subprocess.run([cli, "master", "analytic", src, "--out", out, "--params", json.dumps(params)],
                   check=True, stdout=subprocess.DEVNULL)
    meta = json.loads(out.with_suffix(".json").read_text())
    if meta["source_bits"] != depth:
        raise ValueError("Unexpected effective depth")
    if meta["source_curve"] != params["source_curve"] or meta["container"] != "scene-linear Rec.2020":
        raise ValueError(meta)
    if mode == "protected" and meta["source_bits"] == 8 and "protected" not in meta["clean_skies"]:
        raise ValueError("CLI missing black protection")
    with OpenEXR.File(str(out)) as exr:
        y = (exr.channels()["RGB"].pixels.astype(float) @ Y2020) * 203
    if not np.isfinite(y).all():
        raise ValueError("Non-finite luminance")
    return y


def ramp(cli, folder, depth):
    path = folder / "ramp.png"
    scale = (1 << depth) - 1
    codes = np.rint(np.arange(64) * scale / 255).astype("uint8" if depth == 8 else "uint16")
    if depth == 16:
        codes[1:] += 1  # avoid padded_8bit detection on exact multiples of 257
    data = np.tile(codes.repeat(16), (64, 1))
    if not cv2.imwrite(str(path), np.repeat(data[:, :, None], 3, axis=2)):
        raise OSError(path)
    result = {}
    for mode in MODES:
        full = master(cli, folder, path, mode, depth)
        y = full[32, 8::16]
        if not (np.diff(y) > 0).all():
            raise ValueError("Non-increasing ramp")
        if mode == "default":
            baseline = full
        if mode == "protected":
            np.testing.assert_array_equal(full[data == 0], 0)
            above = (data > 0) if depth == 8 else np.ones_like(data, bool)
            np.testing.assert_array_equal(full[above], baseline[above])
        result[mode] = dict(levels=int(np.unique(y).size), black_peak=float(full[data == 0].max()),
                            samples_nits=y.tolist())
    return result


def score(y, ref, codes):
    top = codes.max(2)
    black = top == 0
    dark = (top > 0) & (top < 8 / 255)
    other = (top >= 8 / 255) & (top <= 32 / 255)
    gain = s10.fit(y, ref, top)
    row = dict(black=int(black.sum()), lifted=int((black & (y > 1e-9)).sum()),
               peak_black=float(y[black].max(initial=0)), dark=int(dark.sum()),
               crushed=int((dark & (y <= 1e-9)).sum()), other=int(other.sum()), exposure_fit=gain)
    # Measure adjacent-pixel luminance differences in stops. The floor prevents
    # zero from dominating the metric. Only use nonzero, very dark SDR samples.
    if gain is not None:
        errors = []
        for axis in (0, 1):
            pairs = np.diff(dark.astype(int), axis=axis) == 0
            pairs &= np.take(dark, range(1, dark.shape[axis]), axis=axis)
            a, b = [np.diff(np.log2(light + 0.001), axis=axis)[pairs] for light in
                    (np.maximum(y * gain, 0), np.maximum(ref, 0))]
            errors.append(abs(a-b))
        row["pairs"] = sum(e.size for e in errors)
        row["error_sum"] = sum(float(e.sum()) for e in errors)
    return row


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("cli", type=Path)
    p.add_argument("folder", type=Path)
    p.add_argument("--previous", type=Path)
    args = p.parse_args()
    args.folder.mkdir(exist_ok=True, parents=True)
    result = {"shots": {}}
    with tempfile.TemporaryDirectory() as td:
        folder = Path(td)
        for depth in (8, 16):
            result[str(depth)] = ramp(args.cli, folder, depth)
        for name, item, _ in items():
            codes, hdr = sd.read_frame(item["sdr_path"], item["hdr_path"], "2020", 1280)
            ref = hdr @ Y2020
            row = {}
            for mode in MODES:
                y = master(args.cli, folder, item["sdr_path"], mode)
                row[mode] = score(y, ref, codes)
                if mode == "default":
                    baseline = y
                    if args.previous:
                        np.testing.assert_array_equal(y, master(args.previous, folder, item["sdr_path"], mode))
                if mode == "protected":
                    row[mode]["changed_nonzero"] = int(np.count_nonzero((codes.max(2) > 0) & (y != baseline)))
                    if row[mode]["lifted"] or row[mode]["changed_nonzero"]:
                        raise ValueError(f"Black protection mismatch on {name}")
            result["shots"][name] = row
            print(name, row["default"]["lifted"], row["protected"]["lifted"], row["protected"]["changed_nonzero"], flush=True)
    result["previous_checked"] = bool(args.previous)
    (args.folder / "scores.json").write_text(json.dumps(result, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
