"""Repeat QA off/on in reverse order on a loop of the existing 24-frame EXRs."""
import argparse
import json
import os
from pathlib import Path
import statistics
import subprocess
import time

import psutil

from tools.g13.extended_delivery import sha


def run(cli, frames, dest, count, qa):
    cmd = [str(cli), "deliver", str(frames), "--target", "hdr10", "--output", str(dest),
           "--fps", "24", "--strict-colour", "--source-space", "rec2020", "--nits-scale", "1",
           "--peak-nits", "1000", "--qa-report", "on" if qa else "off", "--hevc-quality", "qp4"]
    start = time.perf_counter()
    peak = 0
    with dest.with_suffix(".stdout").open("xb") as out, subprocess.Popen(cmd, stdout=out) as proc:
        root = psutil.Process(proc.pid)
        while proc.poll() is None:
            try:
                peak = max(peak, sum(p.memory_info().rss for p in [root, *root.children(recursive=True)]))
            except psutil.NoSuchProcess:
                pass
            time.sleep(.04)
        elapsed = time.perf_counter() - start
        if proc.returncode not in (0, 1):
            raise RuntimeError(f"Delivery failed at {dest}, exit {proc.returncode}")
    result = json.loads(dest.with_suffix(".stdout").read_bytes())
    movie = Path(result["file"])
    if result["frames"] != count or not result["tags_verified"] or result["hevc_quality"] != "qp4":
        raise ValueError(result)
    digest = sha(movie)
    for ext in ("json", "md"):
        if Path(str(dest) + "_qa." + ext).exists() != qa:
            raise ValueError("Unexpected QA publication")
    if qa:
        report = json.loads(Path(str(dest) + "_qa.json").read_bytes())
        render = report["render"]
        if (render["sha256"] != digest or render["measurement_stage"] != "linear_pre_encode"
                or render["frames"] != count):
            raise ValueError("Wrong report provenance")
    decoded = subprocess.check_output(["ffmpeg", "-v", "error", "-i", str(movie), "-map", "0:v:0",
                                       "-pix_fmt", "yuv420p10le", "-f", "hash", "-"], timeout=300)
    return dict(qa=qa, seconds=elapsed, peak=peak, sha256=digest, samples=decoded.decode().strip(),
                maxcll=result["maxcll"], maxfall=result["maxfall"], frames=count)


def repeat(cli, source, dest, loops):
    dest.mkdir(parents=True)
    frames = dest / "input"
    frames.mkdir()
    for n in range(24 * loops):
        os.link(source / f"{n % 24:04d}.exr", frames / f"{n:04d}.exr")
    rows = []
    for n, qa in enumerate([False, True, True, False]):
        row = run(cli, frames, dest / f"run{n}", loops * 24, qa)
        print(dest.name, n, row, flush=True)
        rows.append(row)
        (dest / "runs.json").write_text(json.dumps(rows, indent=2))
        if any(row[k] != rows[0][k] for k in ("maxcll", "maxfall", "samples")):
            raise ValueError("QA changed the decoded frames or light metadata")
    off, on = [statistics.median(r["seconds"] for r in rows if r["qa"] == q) for q in (False, True)]
    result = dict(cli=sha(cli), off=off, on=on, overhead=on / off - 1, rows=rows)
    (dest / "result.json").write_text(json.dumps(result, indent=2))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path)
    p.add_argument("out", type=Path)
    p.add_argument("--loops", type=int, default=2)
    args = p.parse_args()
    for size in ("HD", "UHD"):
        repeat(Path(os.environ["RUDRA_NATIVE_VIDEO"]), args.source.resolve() / size,
               args.out.resolve() / size, args.loops)
