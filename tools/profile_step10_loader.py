#!/usr/bin/env python3
"""1.5 Step 10: where the training loader's time goes, in one process (no GPU, no torch DataLoader).

    .venv\\Scripts\\python.exe tools\\profile_step10_loader.py [--reads 6] [--crops 32]

Prints the seconds per window read and per crop, then cProfile's top functions by cumulative time. Run it with no
training running (the training's readers would share the disk and the CPU).
"""
from __future__ import annotations

import argparse
import cProfile
import pstats
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", default="G:/datasets/corpora/rudra_1_5_mix2")
    ap.add_argument("--reads", type=int, default=6)
    ap.add_argument("--crops", type=int, default=32)
    ap.add_argument("--path-map", action="append", default=[], help="FROM=TO, as train_step10.py")
    ap.add_argument("--threads", type=int, default=1, help="OpenCV threads (training's workers use 1)")
    a = ap.parse_args(argv)
    import cv2
    cv2.setNumThreads(a.threads)
    t = time.time()
    from training.step10_data import Step10Windows
    ds = Step10Windows(a.root, [tuple(m.split("=", 1)) for m in a.path_map], 256, 1)
    print(f"index: {time.time() - t:.1f} s; sources {ds.counts()}")
    ds.draw_many(a.crops, codes_u8=True)   # warm-up
    pr = cProfile.Profile()
    t = time.time()
    pr.enable()
    for _ in range(a.reads):
        ds.draw_many(a.crops, codes_u8=True)
    pr.disable()
    dt = time.time() - t
    print(f"{a.reads} window reads x {a.crops} crops: {dt:.1f} s = {dt / a.reads:.2f} s a read, "
          f"{dt / a.reads / a.crops * 1000:.0f} ms a crop; a batch of 8 needs {dt / a.reads / a.crops * 8:.2f} s from one reader")
    pstats.Stats(pr).sort_stats("cumulative").print_stats(18)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
