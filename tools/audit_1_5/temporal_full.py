"""Measure full native exports with the Row 20 histogram meter."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from temporal_quality import CLIPS
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import row20_flicker_native as rn


def geometry(path):
    data = subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", "v:0",
                                    "-count_packets", "-show_entries", "stream=width,height,nb_read_packets",
                                    "-of", "json", path])
    stream, = json.loads(data)["streams"]
    return [int(stream[k]) for k in ("width", "height", "nb_read_packets")]


def measure(cli, src, mode):
    start = time.monotonic()
    dims = geometry(src)
    with tempfile.TemporaryDirectory() as work:
        movie = Path(work) / f"{mode}.mkv"
        grade = Path(work) / "grade.json"
        grade.write_text(json.dumps(rn.GRADE))
        flags = ["--bright-hold", "adaptive"] if mode == "adaptive" else []
        subprocess.run([cli, "video", "-", src, "--output", movie, "--grade", grade, "--format",
                        "ffv1rgb16", "--audio", "none", "--static-hold", "on", *flags, *rn.input_flags(src)], check=True, stdout=subprocess.DEVNULL)
        report = json.loads(Path(str(movie)+".json").read_text())
        if (report.get("bright_hold", "off") != ("adaptive" if mode == "adaptive" else "off")) or geometry(movie) != dims:
            raise RuntimeError(f"Unexpected export mode or geometry for {src}")
        result = rn.meter(src, movie, 960)
        if result["frames"] != dims[2] or not result["pixels"]:
            raise RuntimeError(f"Incomplete measurement for {src}")
        return dict(mode=mode, geometry=dims, seconds=round(time.monotonic()-start, 2), **result)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("cli", type=Path)
    p.add_argument("folder", type=Path)
    p.add_argument("--video", type=Path, default=Path("D:/video"))
    p.add_argument("--clips", nargs="+", choices=CLIPS, default=CLIPS)
    p.add_argument("--mode", choices=("default", "adaptive"), default="adaptive")
    p.add_argument("--jobs", type=int, choices=range(1, 11), default=1)
    args = p.parse_args()
    if len(set(args.clips)) != len(args.clips):
        p.error("Duplicate clip")
    args.folder.mkdir(exist_ok=True, parents=True)
    digest = hashlib.sha256(args.cli.read_bytes()).hexdigest()
    before = json.loads(Path("configs/experiments/row20_bright_still_hold_1_5.json").read_text())["before"]["t_p95_hold_on"]

    def run(clip):
        src = args.video / (clip+".mp4")
        print("Rendering", src, flush=True)
        row = measure(args.cli, src, args.mode)
        row.update(clip=clip, cli_sha256=digest, source_sha256=hashlib.sha256(src.read_bytes()).hexdigest(),
                   historical=before[clip], rise_check=row["t_p95_stops"] <= before[clip]+.01+1e-9)
        print(row, flush=True)
        (args.folder / (clip+".json")).write_text(json.dumps(row, indent=2))
        if not row["pass"] or not row["rise_check"]:
            return clip

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        failed = list(filter(None, pool.map(run, args.clips)))
    if failed:
        raise SystemExit(f"Outside temporal limits: {failed}")


if __name__ == "__main__":
    main()
