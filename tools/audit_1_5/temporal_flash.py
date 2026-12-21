"""Single-frame near-white light changes for the native analytic hold."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np
from temporal_quality import export, frames, luminance_table


def run(cli, out, rate):
    # Six tiles, each switching once on a different frame. Use 10-bit lossless
    # limited range to exclude Clean Skies, chroma interpolation and HEVC.
    deltas = [4, 8, 12, 20, 32, 80]
    raw = np.full((48, 3, 96, 256), 512, dtype="<u2")
    raw[:, 0] = 384
    centers, events = [], []
    for i, delta in enumerate(deltas):
        x, t = 24 + 40*i, 4+7*i
        raw[:, 0, 32:64, x-12:x+12] = 940-delta
        raw[t, 0, 32:64, x-12:x+12] = 940
        centers.append(x)
        events.append(t)
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        src = root/"flashes.mkv"
        subprocess.run(["ffmpeg", "-v", "error", "-f", "rawvideo", "-s", "256x96", "-r", str(rate),
                        "-pix_fmt", "yuv444p10le", "-i", "-", "-c:v", "ffv1", "-color_range", "tv",
                        "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", src],
                       input=raw.tobytes(), check=True)
        signals = {}
        for mode in ("off", "default", "adaptive"):
            movie, info = export(cli, root, src, mode)
            if info["scene_cuts"] != [0]:
                raise ValueError(info["scene_cuts"])
            codes = np.stack([frame[48, centers] for frame in frames(movie, 256, 96)])
            if codes.shape != (len(raw), len(events), 3):
                raise ValueError(codes.shape)
            signals[mode] = np.log2(luminance_table()[codes] @ [.2627,.6780,.0593])
        rows = []
        for i, t in enumerate(events):
            row = dict(delta=deltas[i], frame=t)
            for mode, light in signals.items():
                step = light[t:t+6, i] - light[t-1, i]
                row[mode] = dict(peak=float(step[0]), tail=float(np.abs(step[1:]).max()),
                                 peak_offset=int(np.argmax(step)))
            rows.append(row)
        print(rate, [(r["delta"], *[round(r[k]["peak"],4) for k in signals],
                      round(r["adaptive"]["tail"],4)) for r in rows], flush=True)
        (out/f"flash-{rate}.json").write_text(json.dumps(rows, indent=2, allow_nan=False))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    args.out.mkdir(exist_ok=True, parents=True)
    for fps in (24, 30, 60):
        run(args.cli, args.out, fps)
        for item in json.loads((args.out/f"flash-{fps}.json").read_text()):
            if item["delta"] >= 8 and item["adaptive"] != item["off"]:
                raise ValueError(f"Flash response changed at {fps} fps: {item}")
