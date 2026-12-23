"""Measure the desktop Clean Compression action against prep.py's 1080p references.

Run from the repo root with the same Qt/FFmpeg environment as rudra_app_tests.
Use a fresh prep.py clips directory to force new cleans instead of cache hits.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess

import numpy as np

from metrics import disp, frames, lift, psnr


def score(reference, source, output):
    # Match metrics.compare's per-frame PSNR averaging. Indexing the transfer
    # curve once per 16-bit code avoids repeating its powers on every pixel.
    lifted = lift(disp(np.arange(65536, dtype=np.float32) / 256))

    def pair(ref, test):
        return (
            psnr(disp(ref[0]), disp(test[0])),
            psnr(lifted[(ref[0] * 256).astype(np.uint16)], lifted[(test[0] * 256).astype(np.uint16)]),
            psnr(np.concatenate(ref[1:]) / 255, np.concatenate(test[1:]) / 255),
        )

    samples = [
        (pair(ref, before), pair(ref, after))
        for ref, before, after in zip(frames(reference), frames(source), frames(output), strict=True)
    ]
    if len(samples) != 48:
        raise ValueError(f"{source} has {len(samples)} frames, expected 48")
    before, after = np.mean(samples, axis=0)
    return {"before": before.tolist(), "after": after.tolist(), "delta": (after - before).tolist()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tests", type=Path)
    parser.add_argument("clips", type=Path)
    parser.add_argument("report", type=Path)
    args = parser.parse_args()
    results = {}
    inventory = Path(__file__).parent / "results" / "results.json"
    for key in json.loads(inventory.read_text(encoding="utf8")):
        clip, encoding, mode = key.split("|")
        if mode != "input":
            continue
        src = (args.clips / f"{clip}_{encoding}.mp4").resolve(strict=True)
        ref = args.clips / f"{clip}_ref.mkv"
        run = subprocess.run(
            [args.tests.resolve(), "--gtest_filter=CleanCompression.ReferenceMovieAuto"],
            env=dict(os.environ, RUDRA_AUTO_CLIP=str(src), RUDRA_EXPECT_CLEAN="", QT_QPA_PLATFORM="offscreen"),
            stdout=subprocess.PIPE, text=True, timeout=300,
        )
        if run.returncode:
            raise RuntimeError(run.stdout)
        out = Path(next(line.removeprefix("AUTO_OUTPUT=") for line in run.stdout.splitlines()
                        if line.startswith("AUTO_OUTPUT=")))
        entry = score(ref, src, out)
        entry["used_original"] = out.samefile(src)
        results[src.stem] = entry
        print(src.stem, entry["delta"], flush=True)
    args.report.write_text(json.dumps(results, indent=2), encoding="utf8")


if __name__ == "__main__":
    main()
