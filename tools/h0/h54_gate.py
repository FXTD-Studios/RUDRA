"""H54 motion-compensated companion to the clipped gate (configs/experiments/h54_gate_1_5.json).
The registered screen-space gate is unchanged and still decides pass or fail."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import sys
import time

import cv2
import numpy as np

from tools.h0 import h52_adaptive as h52, h53_quiet as h53
from tools.h0.h54_diagnose import PANELS, SAVED, a, load, logy, flows, compensated

REG = Path(__file__).resolve().parents[2] / "configs/experiments/h54_gate_1_5.json"


def clipped(frames):
    cfg = a.h.load_config(None)
    return (frames[1:].max(-1) >= cfg["band_lower_codes"]["clipped"]) & (
        abs(np.diff(frames.astype(np.int16), axis=0)).max(-1) <= cfg["still_codes_clipped"])


def companion(images, frames, codes, flow=None):
    cfg = a.h.load_config(None)
    mask = clipped(frames)
    back, ok = flows(codes) if flow is None else flow
    use = mask & ok
    result = {}
    for k, img in images.items():
        step = abs(compensated(logy(img), back)[use])
        n = len(step)
        p95 = float(np.quantile(step, .95)) if n else None
        result[k] = dict(pairs=int(mask.sum()), measured=n, coverage=n / max(int(mask.sum()), 1), p95=p95,
                         result="NOT_MEASURED" if n < cfg["temporal_min_pixels"]
                         else "FAIL" if p95 > cfg["flicker_still_p95_max_stops"] else "PASS")
    return result


def evaluate(root, row):
    light, codes, frames, truth = load(root / row["clip"] / "inputs", row["hashes"])
    images = dict(truth=truth, shipped=light, adaptive=h52.render(light, codes, "adaptive"),
                  quiet=h53.render(light, codes, "quiet"))
    return dict(clip=row["clip"], scene=row["scene"], look=row["look"],
                registered={k: row[k]["bands"]["clipped"] for k in ("shipped", "adaptive", "quiet")},
                companion=companion(images, frames, codes))


def main(dest, budget=150.):
    start = time.monotonic()
    cv2.setNumThreads(1)
    out = Path(dest)
    out.parent.mkdir(parents=True, exist_ok=True)
    done = {(r["panel"], r["clip"]) for r in map(json.loads, out.read_bytes().splitlines())} if out.exists() else set()
    jobs = []
    for panel, root in PANELS.items():
        rows = [json.loads(x) for x in (SAVED / panel / "rows.jsonl").read_bytes().splitlines()]
        jobs += [(panel, Path(root), r) for r in rows if "fidelity" in r and (panel, r["clip"]) not in done]
    with out.open("a") as f, ThreadPoolExecutor(3) as pool:
        for k in range(0, len(jobs), 6):
            if time.monotonic() - start > budget:
                break
            for panel, r in pool.map(lambda j: (j[0], evaluate(j[1], j[2])), jobs[k:k+6]):
                print(json.dumps(dict(panel=panel, registration=a.screen.digest(REG), **r)), file=f, flush=True)
                done.add((panel, r["clip"]))
    print("remaining", sum((p, r["clip"]) not in done for p, _, r in jobs))


if __name__ == "__main__":
    main(sys.argv[1])
