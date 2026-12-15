"""Short G12 synthetic timing study. Run one CLI at a time."""
import argparse
import hashlib
import json
from pathlib import Path
from statistics import median
import subprocess
import time

import numpy as np
import psutil


def pixels(path):
    digest = hashlib.sha256()
    with subprocess.Popen(["ffmpeg", "-v", "error", "-i", str(path), "-pix_fmt", "rgb48le",
                           "-f", "rawvideo", "-"], stdout=subprocess.PIPE) as process:
        while block := process.stdout.read(1024*1024):
            digest.update(block)
    if process.returncode:
        raise RuntimeError("Decode failed")
    return digest.hexdigest()


def run(cli, root):
    root.mkdir(parents=True, exist_ok=False)
    with (root / "times.jsonl").open("x") as log:
        for w, h in ((1920, 1080), (3840, 2160)):
            folder = root / str(w)
            folder.mkdir()
            for i in range(2):
                levels = (np.arange(w, dtype=np.float32)+13*i) % 256
                np.save(folder / f"{i}.npy", np.broadcast_to(levels[None, :, None], (h, w, 3)))
            runs = []
            for i, arm in enumerate("ABBAAB"):
                dst = root / f"{w}_{i}{arm}"
                cmd = [str(cli), "deliver", str(folder), "--target", "ffv1rgb16", "--output", str(dst),
                       "--source-space", "rec2020", "--nits-scale", "1", "--qa-report", "on" if arm=="B" else "off"]
                peak = 0
                start = time.perf_counter()
                with subprocess.Popen(cmd, stdout=subprocess.PIPE) as proc:
                    job = psutil.Process(proc.pid)
                    while proc.poll() is None:
                        try:
                            peak = max(peak, sum(p.memory_info().rss for p in [job, *job.children(recursive=True)]))
                        except psutil.NoSuchProcess:
                            pass
                        time.sleep(.02)
                    elapsed = time.perf_counter()-start
                    if proc.returncode:
                        raise RuntimeError(cmd)
                    result = json.load(proc.stdout)
                if result["frames"] != 2:
                    raise ValueError("Frame count")
                for ext in ("json", "md"):
                    if Path(f"{dst}_qa.{ext}").exists() != (arm=="B"):
                        raise ValueError("Report presence")
                row = dict(width=w, arm=arm, seconds=elapsed, sampled_rss_bytes=peak, pixels=pixels(result["file"]))
                runs.append(row)
                log.write(json.dumps(row)+"\n")
                log.flush()
            a, b = [median(r["seconds"] for r in runs if r["arm"]==key) for key in "AB"]
            same = len({r["pixels"] for r in runs}) == 1
            print(w, a, b, b/a, same, "PASS" if same and b <= 1.1*a else "FAIL", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("cli", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    run(args.cli, args.out)
