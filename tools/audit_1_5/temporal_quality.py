"""Measure temporal stability of native analytic exports decoded from RGB16 PQ."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np

CLIPS = ("fire", "09V", "water", "Porch", "testwindow", "01V", "02V", "03V", "04V", "07V")
MODES = {"default": [], "off": ["--static-hold", "off"], "bright": ["--bright-hold", "on"],
         "adaptive": ["--bright-hold", "adaptive"]}


def export(cli, folder, src, mode):
    out = folder / (mode + ".mkv")
    grade = folder / "grade.json"
    grade.write_text(json.dumps(dict(analytic=True, source_curve="bt1886_shoulder")))
    subprocess.run([cli, "video", "-", src, "--grade", grade, "--output", out, "--input-transfer", "rec709",
                    "--input-primaries", "rec709", "--input-matrix", "bt709", "--input-range", "limited",
                    "--format", "ffv1rgb16", "--audio", "none", *MODES[mode]], check=True, stdout=subprocess.DEVNULL)
    report = json.loads(Path(str(out) + ".json").read_text())
    if mode == "adaptive" and report.get("bright_hold") != "adaptive":
        raise ValueError("Missing adaptive hold flag")
    return out, report


def frames(movie, width, height, source=False):
    pix = "rgb24" if source else "rgb48le"
    dtype = np.dtype("u1" if source else "<u2")
    with subprocess.Popen(["ffmpeg", "-v", "error", "-i", movie, "-map", "0:v:0", "-pix_fmt", pix,
                           "-f", "rawvideo", "-"], stdout=subprocess.PIPE) as proc:
        while True:
            raw = proc.stdout.read(width * height * 3 * dtype.itemsize)
            if not raw:
                break
            yield np.frombuffer(raw, dtype).reshape(height, width, 3)
        if proc.wait():
            raise ValueError("Decode failed")


def luminance_table():
    v = (np.arange(65536) / 65535.) ** (32/2523)
    return 10000 * (np.maximum(v - 3424/4096, 0) / (2413/128 - 2392/128*v)) ** (16384/2610)


def measure(src, out, report, width, height):
    lut = luminance_table()
    changes = []
    prev = None
    for index, (codes, frame) in enumerate(zip(frames(src, width, height, True), frames(out, width, height), strict=True)):
        y = lut[frame] @ np.array([.2627, .6780, .0593])
        if prev is not None and index not in report["scene_cuts"]:
            pc, py = prev
            still = ((codes.max(2) >= 250) & (np.abs(codes.astype(np.int16)-pc).max(2) <= 2)
                     & (y > 0) & (py > 0))
            if still.any():
                changes.append(abs(np.log2(y[still]/py[still])))
        prev = codes, y
    d = np.concatenate(changes) if changes else np.empty(0)
    rows = [f for f in report["frames"] if f["flicker_ev"] is not None]
    if not rows:
        raise ValueError("No frame pairs to measure")
    return dict(frames=index+1, cuts=report["scene_cuts"], samples=int(d.size),
                p95=float(np.percentile(d, 95)) if d.size else None,
                p99=float(np.percentile(d, 99)) if d.size else None,
                global_ev=float(np.mean([r["flicker_ev"] for r in rows])),
                local_ev=float(np.mean([r["local_flicker_ev"] for r in rows])))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("cli", type=Path)
    p.add_argument("folder", type=Path)
    p.add_argument("--video", type=Path, default=Path("D:/video"))
    p.add_argument("--width", type=int, default=960)
    p.add_argument("--start", type=int, default=0)
    p.add_argument("--frames", type=int, default=24)
    p.add_argument("--clips", nargs="+", choices=CLIPS, default=CLIPS)
    p.add_argument("--modes", nargs="+", choices=MODES, default=["default"])
    args = p.parse_args()
    if args.start < 0 or args.frames < 2 or args.width <= 0 or args.width % 2:
        p.error("Expected a nonnegative start, at least two frames and a positive even width")
    args.folder.mkdir(parents=True, exist_ok=True)
    w, h = args.width, round(args.width * 9/32)*2
    for clip in args.clips:
        with tempfile.TemporaryDirectory() as td:
            folder = Path(td)
            src = folder / "src.mkv"
            subprocess.run(["ffmpeg", "-v", "error", "-i", args.video / (clip+".mp4"), "-an", "-frames:v",
                            str(args.frames), "-vf", f"trim=start_frame={args.start},setpts=PTS-STARTPTS,scale={w}:{h}:flags=area", "-pix_fmt", "yuv420p10le",
                            "-c:v", "ffv1", "-color_range", "tv", "-colorspace", "bt709", "-color_primaries",
                            "bt709", "-color_trc", "bt709", src], check=True)
            for mode in args.modes:
                out, report = export(args.cli, folder, src, mode)
                row = measure(src, out, report, w, h)
                if row["frames"] != args.frames:
                    raise ValueError("Incomplete render")
                row.update(start=args.start, width=w, height=h, mode=mode, clip=clip)
                (args.folder / (clip+"-"+mode+".json")).write_text(json.dumps(row, indent=2, allow_nan=False))
                print(clip, mode, row["frames"], row["samples"], row["p95"], flush=True)


if __name__ == "__main__":
    main()
