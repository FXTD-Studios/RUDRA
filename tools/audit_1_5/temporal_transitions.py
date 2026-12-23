"""Compare native temporal holds with independent frames on known changes."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np
from temporal_quality import export, frames, luminance_table


def pattern():
    # Limited-range 10-bit Rec.709. Keep a constant patch across a global scene cut.
    a = np.full((60, 3, 96, 256), 512, dtype="<u2")
    y = a[:, 0]
    y[:5] = 256
    y[5:10] = 800
    y[:10, :, :32] = 400
    y[10:26] = np.arange(360, 424, 4)[:, None, None]
    y[26:42] = 220
    for i in range(16):
        y[26+i, :, 32+i*8:64+i*8] = 940
    y[42:50] = 600
    # Static luma with an abrupt change of chroma inside a small patch.
    a[42:46, 1, 24:72, 96:160] = 270
    a[46:50, 2, 24:72, 96:160] = 820
    y[50:60] = 64
    return a


def test(cli, folder, mode, src):
    movie, report = export(cli, folder, src, mode)
    rgb = np.stack(list(frames(movie, 256, 96)))
    if rgb.shape != (60, 96, 256, 3):
        raise ValueError(rgb.shape)
    return rgb, report["scene_cuts"]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("cli", type=Path)
    p.add_argument("folder", type=Path)
    p.add_argument("--previous", type=Path, help="Compare legacy modes with the previous CLI")
    args = p.parse_args()
    args.folder.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as td:
        folder = Path(td)
        src = folder / "transition.mkv"
        raw = pattern()
        subprocess.run(["ffmpeg", "-v", "error", "-f", "rawvideo", "-s", "256x96", "-r", "24",
                        "-pix_fmt", "yuv444p10le", "-i", "-", "-c:v", "ffv1", "-color_range", "tv",
                        "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", src],
                       input=raw.tobytes(), check=True)
        baseline, _ = test(args.cli, folder, "off", src)
        lut = luminance_table()
        y0 = lut[baseline] @ [0.2627, 0.6780, 0.0593]
        for mode in ("default", "bright", "adaptive"):
            rgb, cuts = test(args.cli, folder, mode, src)
            if args.previous and mode in ("default", "bright"):
                with tempfile.TemporaryDirectory() as prevdir:
                    old, old_cuts = test(args.previous, Path(prevdir), mode, src)
                    np.testing.assert_array_equal(rgb, old)
                    if cuts != old_cuts:
                        raise AssertionError("Cut list changed")
            y = lut[rgb] @ [0.2627, 0.6780, 0.0593]
            err = np.abs(np.log2((y+.001)/(y0+.001)))
            delta = np.abs(rgb.astype(np.int32) - baseline)
            centers = [int(np.argmax(y[26+i, 48] > 0.5*(y0[26+i, 48].max()+y0[26+i, 48].min())))
                       for i in range(16)]
            row = dict(cuts=cuts, cut_max_code=int(delta[cuts].max()),
                       freeze_max_code=int(np.abs(np.diff(rgb[:5].astype(int), axis=0)).max()),
                       fade_reversals=int((np.diff(y[10:26, 48, 128]) <= 0).sum()),
                       fade_peak_ev=float(err[10:26].max()), motion_peak_ev=float(err[26:42].max()),
                       position_error=max(abs(c-32-i*8) for i,c in enumerate(centers)),
                       chroma_switch_ev=err[46:50, 48, 128].tolist(), black_max_code=int(rgb[50:].max()))
            row["color_switch_max_code"] = int(delta[46:50, 36:60, 108:150].max())
            print(mode, row)
            (args.folder / ("transition-"+mode+".json")).write_text(json.dumps(row, indent=2))
            if mode == "adaptive" and row["color_switch_max_code"] != 0:
                raise AssertionError(row)
            if cuts != [0, 5, 10, 26, 42, 50] or any(row[k] for k in
                    ("cut_max_code", "freeze_max_code", "fade_reversals", "position_error", "black_max_code")):
                raise AssertionError(row)


if __name__ == "__main__":
    main()
