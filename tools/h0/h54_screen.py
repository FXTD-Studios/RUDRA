"""H54 step-space screen of production-safe direction predictors. Truth scores only."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import sys
import time

import cv2
import numpy as np

from tools.h0 import h53_quiet as h53
from tools.h0.h54_diagnose import PANELS, SAVED, a, load, logy, flows

CAP = .09375


def predictors(light, codes, back, ok):
    """Motion-induced step predicted from the shipped frames' own spatial structure."""
    log = logy(light).astype(np.float32)
    h, w = log.shape[1:]
    gx, gy = np.meshgrid(np.arange(w, dtype=np.float32), np.arange(h, dtype=np.float32))
    prev_warp, cur_warp = [], []
    for i, (mx, my) in enumerate(back):
        # Previous frame sampled where content came from, versus its value here.
        prev_warp.append(cv2.remap(log[i], mx, my, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE) - log[i])
        # Current frame here, versus current frame displaced the opposite way.
        fx, fy = 2 * gx - mx, 2 * gy - my
        cur_warp.append(log[i + 1] - cv2.remap(log[i + 1], fx, fy, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE))
    p1, p2 = np.stack(prev_warp), np.stack(cur_warp)
    return dict(prev=np.where(ok, p1, 0), cur=np.where(ok, p2, 0), mean=np.where(ok, (p1 + p2) / 2, 0))


def screen(root, row):
    light, codes, frames, truth = load(root / row["clip"] / "inputs", row["hashes"])
    cfg = a.h.load_config(None)
    mask = (frames[1:].max(-1) >= cfg["band_lower_codes"]["clipped"]) & (
        abs(np.diff(frames.astype(np.int16), axis=0)).max(-1) <= cfg["still_codes_clipped"])
    quiet = h53.render(light, codes, "quiet")
    ref = np.diff(logy(truth), axis=0)[mask]
    ship = np.diff(logy(light), axis=0)[mask]
    q = np.diff(logy(quiet), axis=0)[mask]
    back, ok = flows(codes)
    moving = abs(ref) > .10
    res = dict(clip=row["clip"], look=row["look"], pairs=len(ref), moving=int(moving.sum()))
    def score(out):
        e = abs(out - ref)
        return dict(moving=float(e[moving].sum()), stable=float(e[~moving].sum()),
                    exceed=int((abs(out) > .10).sum()))
    res["shipped"], res["quiet"] = score(ship), score(q)
    pr = {k: v[mask] for k, v in predictors(light, codes, back, ok).items()}
    agree = np.sign(pr["prev"]) == np.sign(pr["cur"])
    limit = row["shipped"]["bands"]["clipped"]["p95"] + .01
    cap = min(CAP, limit - .004)
    for name, use in (("all", np.ones_like(agree)), ("agree", agree)):
        for t in (0., .01):
            for gain in (2., 3.):
                add = np.where(use & (abs(pr["mean"]) > t), np.clip(gain * pr["mean"], -cap, cap), 0.)
                out = np.where(abs(q) < abs(add), add, q)
                sc = score(out)
                p95 = float(np.quantile(abs(out), .95))
                sc.update(p95=p95, absolute=p95 <= .10, relative=p95 <= limit)
                res[f"{name}{t:g}_x{gain:g}"] = sc
    res["quiet"].update(p95=float(np.quantile(abs(q), .95)))
    return res


def main(dest, budget=150.):
    start = time.monotonic()
    cv2.setNumThreads(1)
    out = Path(dest)
    done = {(r["panel"], r["clip"]) for r in map(json.loads, out.read_bytes().splitlines())} if out.exists() else set()
    jobs = []
    for panel, root in PANELS.items():
        rows = [json.loads(x) for x in (SAVED / panel / "rows.jsonl").read_bytes().splitlines()]
        jobs += [(panel, Path(root), r) for r in rows if "fidelity" in r and (panel, r["clip"]) not in done]
    with out.open("a") as f, ThreadPoolExecutor(3) as pool:
        for k in range(0, len(jobs), 6):
            if time.monotonic() - start > budget:
                break
            for panel, r in pool.map(lambda j: (j[0], screen(j[1], j[2])), jobs[k:k+6]):
                print(json.dumps(dict(panel=panel, **r)), file=f, flush=True)
                done.add((panel, r["clip"]))
    print("remaining", sum((p, r["clip"]) not in done for p, _, r in jobs))


if __name__ == "__main__":
    main(sys.argv[1])
