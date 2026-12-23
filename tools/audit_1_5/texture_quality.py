"""Check spatial cleanup on low-contrast stripes, a ramp, noise and paired shots."""
import argparse
import json
from pathlib import Path
import tempfile

import cv2
import numpy as np
from shadow_quality import master, MODES
from skin_quality import items, sd, Y2020


MODES["lines"] = {"protect_texture": True}


def chart(cli, tmp, modes):
    x = np.arange(1024)
    ramp = 64 + x / 32
    noise = np.random.default_rng(15).normal(0, 0.7, (64, len(x)))
    bands = [np.broadcast_to(np.rint(ramp), noise.shape), np.rint(96 + noise),
             np.broadcast_to(np.where(x < 512, 64, 144), noise.shape)]
    for width in (1, 2, 4, 8):
        bands.append(np.broadcast_to(96 + (x // width) % 2, noise.shape))
    src = np.vstack(bands).astype(np.uint8)
    path = tmp / "codes.png"
    if not cv2.imwrite(str(path), np.repeat(src[:, :, None], 3, axis=2)):
        raise OSError(path)
    results = {}
    for mode in modes:
        # All patches are neutral and below the shoulder. Report equivalent 8-bit codes.
        y = master(cli, tmp, path, mode)
        decoded = 255 * (np.maximum(y, 0) / 203) ** (1/2.4)
        patches = decoded.reshape(len(bands), 64, -1)[:, 16:-16, 16:-16]
        edge = patches[2, 16, 495:497]
        row = dict(ramp_rmse=float(np.mean((patches[0] - ramp[16:-16])**2)**0.5),
                   ramp_max_jump=float(np.max(np.abs(np.diff(patches[0])))),
                   noise_sd=float(patches[1].std()), edge=float(edge[1]-edge[0]),
                   overshoot=float(max(0, patches[2].max()-144, 64-patches[2].min())))
        for i, width in enumerate((1, 2, 4, 8)):
            mask = bands[3+i][16:-16, 16:-16] == 97
            a = patches[3+i]
            row[f"stripe_{width}"] = float(a[mask].mean()-a[~mask].mean())
        if mode == "lines":
            np.testing.assert_allclose(row["ramp_rmse"], results["default"]["ramp_rmse"], atol=1e-6)
            if min(row[f"stripe_{w}"] for w in (1, 2, 4, 8)) < .99 or row["overshoot"] > .001:
                raise ValueError("Fine line or sharp edge regression")
        results[mode] = row
        print(mode, {k: round(v, 5) for k, v in row.items()}, flush=True)
    return results


def detail(a):
    log = np.log2(np.maximum(a, 0.001))
    return log - cv2.GaussianBlur(log, (7, 7), 1.0)


def compare(cli, tmp, item, modes, previous):
    codes, hdr = sd.read_frame(item["sdr_path"], item["hdr_path"], "2020", 1280)
    truth = hdr @ Y2020
    ref = detail(truth)
    top = codes.max(2)
    interior = cv2.erode(((top >= 32/255) & (top <= 160/255) & (truth >= 0.1)).astype("uint8"),
                         np.ones((7, 7), "uint8")).astype(bool)
    masks = {"flat": interior & (abs(ref) <= .005), "texture": interior & (abs(ref) >= .05)}
    result = {}
    for mode in modes:
        y = master(cli, tmp, item["sdr_path"], mode)
        if mode == "default" and previous:
            np.testing.assert_array_equal(y, master(previous, tmp, item["sdr_path"], mode))
        d = detail(y)
        result[mode] = {k: dict(count=int(m.sum()), error=float(np.abs(d[m]-ref[m]).sum()),
                                contrast=float(np.abs(d[m]).sum())) for k, m in masks.items()}
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("cli", type=Path)
    p.add_argument("folder", type=Path)
    p.add_argument("--previous", type=Path)
    p.add_argument("--chart-only", action="store_true")
    args = p.parse_args()
    args.folder.mkdir(parents=True, exist_ok=True)
    modes = ["default", "off", "lines"]
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        results = {"chart": chart(args.cli, tmp, modes), "shots": {}}
        if not args.chart_only:
            for name, item, _ in items():
                results["shots"][name] = compare(args.cli, tmp, item, modes, args.previous)
            for key in ("texture", "flat"):
                for mode in modes:
                    rows = [r[mode][key] for r in results["shots"].values()]
                    n = sum(r["count"] for r in rows)
                    print(key, mode, n, *(sum(r[k] for r in rows)/n for k in ("error", "contrast")))
        (args.folder / "scores.json").write_text(json.dumps(results, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
