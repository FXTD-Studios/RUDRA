"""H54 oracle bound: best signed-step accuracy any output can reach under the
0.10-stop absolute clipped gate. Uses HDR truth, so it is a diagnostic bound
only and never a candidate. Works in step space (no re-rendering); the gate is
approximated as at most 4.9% of clipped pairs above 0.10 stop."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import sys
import time

import cv2
import numpy as np

from tools.h0 import h53_quiet as h53
from tools.h0.h54_diagnose import PANELS, SAVED, a, load, logy

SHARE = .049


def steps(root, row):
    light, codes, frames, truth = load(root / row["clip"] / "inputs", row["hashes"])
    cfg = a.h.load_config(None)
    mask = (frames[1:].max(-1) >= cfg["band_lower_codes"]["clipped"]) & (
        abs(np.diff(frames.astype(np.int16), axis=0)).max(-1) <= cfg["still_codes_clipped"])
    quiet = h53.render(light, codes, "quiet")
    return [np.diff(logy(x), axis=0)[mask] for x in (truth, light, quiet)]


def sums(out, ref):
    moving = abs(ref) > .10
    e = abs(out - ref)
    return dict(moving=float(e[moving].sum()), stable=float(e[~moving].sum()),
                exceed=int(np.count_nonzero(abs(out) > .10)))


def bound(root, row):
    ref, ship, quiet = steps(root, row)
    n = len(ref)
    budget = int(SHARE * n)
    # Any output: clip to the gate, spend the budget on the largest truth steps.
    any_out = np.clip(ref, -.10, .10)
    big = np.argsort(-(abs(ref) - .10), kind="stable")[:budget]
    any_out[big] = ref[big]
    # Choose between shipped and H53 per pair with truth, under the same budget.
    gain = abs(quiet - ref) - abs(ship - ref)
    out = quiet.copy()
    free = (gain > 0) & (abs(ship) <= .10)
    out[free] = ship[free]
    room = budget - int(np.count_nonzero(abs(out) > .10))
    cand = np.flatnonzero((gain > 0) & (abs(ship) > .10) & (abs(out) <= .10))
    take = cand[np.argsort(-gain[cand], kind="stable")[:max(room, 0)]]
    out[take] = ship[take]
    return dict(clip=row["clip"], look=row["look"], pairs=n, moving=int((abs(ref) > .10).sum()),
                shipped=sums(ship, ref), quiet=sums(quiet, ref),
                oracle_any=sums(any_out, ref), oracle_select=sums(out, ref))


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
            for panel, r in pool.map(lambda j: (j[0], bound(j[1], j[2])), jobs[k:k+6]):
                print(json.dumps(dict(panel=panel, **r)), file=f, flush=True)
                done.add((panel, r["clip"]))
    print("remaining", sum((p, r["clip"]) not in done for p, _, r in jobs))


if __name__ == "__main__":
    main(sys.argv[1])
