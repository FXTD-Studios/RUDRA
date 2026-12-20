"""H54 motion diagnosis. Offline only.

HDR truth labels pairs for scoring. The motion features use decoded SDR codes
and rendered light only, so they are available to a production candidate.
"""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import sys

import cv2
import numpy as np

from tools.h0 import h34_stabilize as trial, h53_quiet as h53
from tools.h0.h49_cache import a
from tools.h0.h49_edges import load

PANELS = {"h18": "tmp/h18_inputs", "h49": "tmp/h49_inputs26", "h50": "tmp/h50_inputs",
          "h51": "tmp/h51_inputs", "h52": "tmp/h52_inputs", "fresh": "tmp/h53_inputs"}
SAVED = Path("reports/h0/h53_quiet")


def luma8(codes):
    y = codes.astype(np.float32) @ np.array([.2126, .7152, .0722], np.float32) / 257
    return np.clip(np.rint(y), 0, 255).astype(np.uint8)


def flows(codes):
    """Backward flow (frame t -> t-1) and a forward-backward consistency mask."""
    dis = cv2.DISOpticalFlow_create(cv2.DISOPTICAL_FLOW_PRESET_MEDIUM)
    y = luma8(codes)
    h, w = y.shape[1:]
    gx, gy = np.meshgrid(np.arange(w, dtype=np.float32), np.arange(h, dtype=np.float32))
    back, ok = [], []
    for p, q in zip(y, y[1:]):
        b = dis.calc(q, p, None)
        f = dis.calc(p, q, None)
        mx, my = gx + b[..., 0], gy + b[..., 1]
        fx = cv2.remap(f[..., 0], mx, my, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
        fy = cv2.remap(f[..., 1], mx, my, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
        inside = (mx >= 0) & (mx <= w - 1) & (my >= 0) & (my <= h - 1)
        back.append((mx, my))
        ok.append(inside & (np.hypot(fx + b[..., 0], fy + b[..., 1]) <= .5))
    return back, np.stack(ok)


def logy(images):
    return np.log2(np.maximum(np.stack([trial.h22.QA._luminance_2020(x, "rec2020")
                                         for x in images]).astype(np.float64), 1e-12))


def compensated(log, back):
    """Step from the motion-compensated previous frame, per pair."""
    out = []
    for i, (mx, my) in enumerate(back):
        prev = cv2.remap(log[i].astype(np.float32), mx, my, cv2.INTER_LINEAR,
                         borderMode=cv2.BORDER_REPLICATE)
        out.append(log[i + 1] - prev)
    return np.stack(out)


def gate(images, frames):
    cfg = a.h.load_config(None)
    meter = a.h.QaMeter(a.h.Encoding("rec2020", 1., "display"), cfg, None, [0])
    for i, (x, src) in enumerate(zip(images, frames)):
        meter.add(x.astype(np.float32), frame_number=i, source_codes=src)
    return a.h.stats(meter.bands["clipped"], cfg)


def count(m):
    return int(np.count_nonzero(m))


def diagnose(root, row):
    light, codes, frames, truth = load(root / row["clip"] / "inputs", row["hashes"])
    quiet = h53.render(light, codes, "quiet")
    cfg = a.h.load_config(None)
    mask = (frames[1:].max(-1) >= cfg["band_lower_codes"]["clipped"]) & (
        abs(np.diff(frames.astype(np.int16), axis=0)).max(-1) <= cfg["still_codes_clipped"])
    back, consistent = flows(codes)
    logs = {k: logy(v) for k, v in (("truth", truth), ("shipped", light), ("quiet", quiet))}
    screen = {k: np.diff(v, axis=0) for k, v in logs.items()}
    mc = {k: compensated(v, back) for k, v in logs.items()}
    ref = screen["truth"][mask]
    moving = abs(ref) > .10
    ship = screen["shipped"][mask]
    q = screen["quiet"][mask]
    strong = abs(ship) > .10
    genuine = strong & moving & (ship * ref > 0)
    reverse = strong & moving & (ship * ref <= 0)
    spurious = strong & ~moving
    suppressed = strong & (abs(q) <= .10)
    explained = consistent[mask] & (abs(mc["shipped"][mask]) <= .05)
    truth_mc = abs(mc["truth"][mask])
    flowmag = np.hypot(*[np.stack([b[k] for b in back]) - g for k, g in enumerate(
        np.meshgrid(np.arange(light.shape[2]), np.arange(light.shape[1])))])
    result = dict(clip=row["clip"], scene=row["scene"], look=row["look"], pairs=int(mask.sum()),
                  moving=count(moving), stable=count(~moving),
                  gate={k: gate(v, frames) for k, v in (("truth", truth), ("shipped", light), ("quiet", quiet))},
                  truth_moving_mc_explained=count(moving & consistent[mask] & (truth_mc <= .10)),
                  truth_moving_consistent=count(moving & consistent[mask]),
                  median_flow_px=float(np.median(flowmag[mask])) if mask.any() else None,
                  strong=count(strong),
                  categories={name: dict(n=count(m), suppressed=count(m & suppressed),
                                         explained=count(m & explained),
                                         explained_suppressed=count(m & explained & suppressed))
                              for name, m in (("genuine", genuine), ("reverse", reverse),
                                              ("spurious", spurious))})
    for k in ("shipped", "quiet"):
        d = screen[k][mask]
        result[k + "_mae"] = dict(moving=float(abs(d - ref)[moving].sum()),
                                  stable=float(abs(d - ref)[~moving].sum()))
    return result


def main(dest, budget=150.):
    """Resumable: append rows, skip finished views, stop after the time budget."""
    import time
    start = time.monotonic()
    cv2.setNumThreads(1)
    dest = Path(dest)
    dest.mkdir(parents=True, exist_ok=True)
    out = dest / "rows.jsonl"
    done = {(r["panel"], r["clip"]) for r in map(json.loads, out.read_bytes().splitlines())} if out.exists() else set()
    jobs = []
    for panel, root in PANELS.items():
        rows = [json.loads(x) for x in (SAVED / panel / "rows.jsonl").read_bytes().splitlines()]
        jobs += [(panel, Path(root), r) for r in rows if "fidelity" in r and (panel, r["clip"]) not in done]
    with out.open("a") as f, ThreadPoolExecutor(3) as pool:
        for k in range(0, len(jobs), 6):
            if time.monotonic() - start > budget:
                break
            for panel, row in pool.map(lambda j: (j[0], diagnose(j[1], j[2])), jobs[k:k+6]):
                print(json.dumps(dict(panel=panel, **row), allow_nan=False), file=f, flush=True)
                done.add((panel, row["clip"]))
    remaining = sum((p, r["clip"]) not in done for p, _, r in jobs)
    print("remaining", remaining, flush=True)


if __name__ == "__main__":
    main(sys.argv[1])
