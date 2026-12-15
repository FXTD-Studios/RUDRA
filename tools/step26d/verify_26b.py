#!/usr/bin/env python3
"""Step 26d, task 0: reproduce Step 26b's reported numbers with Step 26b's own code, without touching its frozen
results (reports/step26b) or any setting.

  v1v2    the 60 frozen Step 26b test composites (configs/step26b_reflection_test_recipes.jsonl, SHA-256 checked):
          V1 Base/master error ratio, share of clips improved, 95 % bootstrap interval; V2 no-pane change
  window  the real check shots in D:/video (no glass in any): Step 26b at full strength (Base = master - S) inside the
          centred window (40 % x 40 %, mask over 0.99): mean |log2 Y_Base - log2 Y_master| and the share of pixels
          changed by more than 0.1 stop, per shot. This is the definition in Step 26b's registration
          ("informational_after_scoring_2026_12_11"); the original script (/tmp/r26/winchange.py) is gone

Nothing here is a gate and nothing is tuned: it only reruns 26b. Results go to reports/step26d/baseline_26b/.

    python tools/step26d/verify_26b.py v1v2   --workers 3
    python tools/step26d/verify_26b.py window --workers 2
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import step26b_reflection_shot as b  # noqa: E402

OUT = REPO / "reports" / "step26d" / "baseline_26b"
b.ITEMS = OUT / "items"          # never 26b's own cache: every number here is computed again
MNT = os.path.expanduser("~/mnt")
MAPS = [("G:\\datasets\\corpora\\rudra_1_5_mix2", MNT + "/rudra_1_5_mix2"),
        ("G:\\datasets\\corpora\\rudra_reflection_composites_1_5", MNT + "/rudra_reflection_composites_1_5")]


def _init():
    b.gc.MAPS[:] = MAPS


def _score(r):
    _init()
    return b.score_clip(r)


def cmd_v1v2(a) -> int:
    _init()
    reg = json.loads(b.REG.read_text(encoding="utf-8"))["frozen_test_recipes"]
    if hashlib.sha256(b.RECIPES.read_bytes()).hexdigest() != reg["sha256"]:
        sys.exit("Step 26b's test recipes do not match their frozen SHA-256")
    recipes = b.load_recipes()
    b.ITEMS.mkdir(parents=True, exist_ok=True)
    t0, rows = time.time(), []
    with ProcessPoolExecutor(max(1, a.workers), initializer=_init) as ex:
        for k, row in enumerate(ex.map(_score, recipes), 1):
            rows.append(row)
            if k % 5 == 0 or k == len(recipes):
                print(f"  {k}/{len(recipes)} ({time.time() - t0:.0f} s)", flush=True)
    s = b.summary(rows)
    reported = json.loads(b.REG.read_text(encoding="utf-8"))["result_2026_12_11"]
    res = {"recipes_sha256": reg["sha256"], "settings": b.SET, "summary": s,
           "reported_2026_12_11": {"V1": reported["V1"], "V2": reported["V2"]}, "rows": rows}
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "v1v2.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    print(json.dumps(s, indent=1))
    return 0


def window_shot(job) -> dict:
    movie, width = job
    from step10_flicker import frames as movie_frames
    out = b.ITEMS / f"window_{Path(movie).stem}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    r = b.SET["radius"]
    preps = {i: b._prep(b.lin_of(c8)) for i, c8 in enumerate(movie_frames(Path(movie), width))}
    cache = b.all_pairs(preps, r, {})
    on, med = b.shot_is_on(cache)
    del preps
    frames, codes, sp, ch, big = {}, {}, None, [], []
    lum = lambda x: np.maximum(x @ b.Y709, 1e-6)  # noqa: E731

    def step(t, last):
        nonlocal sp
        if sp is None:
            h, w = frames[t].shape[:2]
            sp = b.Split(w, h, b.CENTRE)
        S = sp.S(frames, codes, t, cache, range(t - r, min(t + r, last) + 1)) if on else np.zeros_like(frames[t])
        inside = sp.wm > 0.99
        d = np.abs(np.log2(lum(frames[t] - S)[inside]) - np.log2(lum(frames[t])[inside]))
        ch.append(float(d.mean()))
        big.append(float((d > 0.1).mean()))
        for k in [k for k in frames if k < t - r + 1]:
            frames.pop(k)
            codes.pop(k)

    i, t = -1, 0
    for i, c8 in enumerate(movie_frames(Path(movie), width)):
        codes[i], frames[i] = c8, b.lin_of(c8)
        while t <= i - r:
            step(t, i)
            t += 1
    while t <= i:
        step(t, i)
        t += 1
    res = {"shot": Path(movie).stem, "frames": i + 1, "on": bool(on), "ecc_median": med,
           "change": float(np.mean(ch)), "share_over_0.1": float(np.mean(big))}
    b.ITEMS.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def cmd_window(a) -> int:
    movies = sorted(str(p) for p in Path(a.video).iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mkv"))
    b.ITEMS.mkdir(parents=True, exist_ok=True)
    t0, shots = time.time(), []
    with ProcessPoolExecutor(max(1, a.workers)) as ex:
        for s in ex.map(window_shot, [(m, a.width) for m in movies]):
            shots.append(s)
            print(f"  {s['shot']}: on {s['on']} (ECC {s['ecc_median']:.3f}) change {s['change']:.3f}, "
                  f">0.1 stop {s['share_over_0.1']:.0%} ({time.time() - t0:.0f} s)", flush=True)
    reported = json.loads(b.REG.read_text(encoding="utf-8"))["informational_after_scoring_2026_12_11"]["shots"]
    (OUT / "window.json").write_text(json.dumps({"width": a.width, "shots": shots, "reported_2026_12_11": reported},
                                                indent=1), encoding="utf-8")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("v1v2", "window"))
    ap.add_argument("--workers", type=int, default=3)
    ap.add_argument("--video", default=MNT + "/video")
    ap.add_argument("--width", type=int, default=960)
    a = ap.parse_args(argv)
    return {"v1v2": cmd_v1v2, "window": cmd_window}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
