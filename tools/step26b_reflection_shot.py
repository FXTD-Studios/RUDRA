#!/usr/bin/env python3
"""1.5 Step 26b: Reflection from the whole shot, guarded (configs/experiments/step26b_reflection_shot_guarded_1_5.json).
A research prototype, scored once before anything is ported to the engine.

Step 26's method (frames around t lined up on frame t; what is behind the glass is the darkest of them; S = frame t -
that) passed its composites but added flicker on 3 of the 10 check shots: at still bright pixels the darkest of the
lined-up neighbours changes as frames enter and leave the window wherever frames do not line up. Step 26b keeps the
method and adds, as registered:

  sliding window   every frame sees its own neighbours t-8..t+8
  pair check       a neighbour whose ECC score is under 0.5 is left out
  shot check       Shot mode runs only if the shot's median ECC score is 0.8 or more (else S = 0: it leaves it alone)
  rank             the second darkest of the lined-up frames (frame t included), never above frame t
  hold Base        where a pixel's codes changed by 2 or less since the previous frame, what is behind the glass is held
                   from when the pixel went still (only clipped to this frame), so the output cannot change faster
                   than the source there
  code step        S less one 8-bit code step of the source: a difference within one code is no evidence

    python tools/step26b_reflection_shot.py plan                       # fresh test recipes (seed 20261211), frozen once
    python tools/step26b_reflection_shot.py test    [--workers 4]      # the fresh test composites, once (resumes)
    python tools/step26b_reflection_shot.py flicker [--video D:\\video] [--workers 4]   # the ten check shots (resumes)
    python tools/step26b_reflection_shot.py report                     # reports/step26b/reflection_shot.md
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO))
import cv2  # noqa: E402
import step24_glass_composites as gc  # noqa: E402

REG = REPO / "configs" / "experiments" / "step26b_reflection_shot_guarded_1_5.json"
RECIPES = REPO / "configs" / "step26b_reflection_test_recipes.jsonl"
OUT = REPO / "reports" / "step26b"
ITEMS = OUT / "items"
FRESH_SEED = 20261211
Y709 = np.array([0.2126, 0.7152, 0.0722], np.float32)
FEATHER = 0.03
CENTRE = {"cx": 0.5, "cy": 0.5, "w": 0.4, "h": 0.4}
SET = {"radius": 8, "q": 1, "still_codes": 2, "code_step": 1.0, "pair_ecc_min": 0.5, "shot_ecc_median_min": 0.8}
BOOT_SEED, DRAWS = 20261211, 10000

# ---------------------------------------------------------------- the method


def _prep(lin: np.ndarray) -> np.ndarray:
    y = np.log2(np.maximum(lin @ Y709, 1e-4)).astype(np.float32)
    h, w = y.shape
    s = cv2.resize(y, (w // 2, h // 2), interpolation=cv2.INTER_AREA)
    return (s - cv2.GaussianBlur(s, (0, 0), 6)).astype(np.float32)


def align(ref_p: np.ndarray, mov_p: np.ndarray):
    """(the full-size homography taking frame t's coordinates to the other frame's, its ECC score), or (None, 0)."""
    try:
        (dx, dy), _ = cv2.phaseCorrelate(ref_p.astype(np.float64), mov_p.astype(np.float64))
        warp = np.array([[1, 0, dx], [0, 1, dy], [0, 0, 1]], np.float32)
        crit = (cv2.TERM_CRITERIA_EPS | cv2.TERM_CRITERIA_COUNT, 60, 1e-5)
        cc, warp = cv2.findTransformECC(ref_p, mov_p, warp, cv2.MOTION_HOMOGRAPHY, crit, None, 5)
    except cv2.error:
        return None, 0.0
    S = np.diag([2.0, 2.0, 1.0]).astype(np.float32)
    return (S @ warp @ np.linalg.inv(S)).astype(np.float32), float(cc)


def window_mask(win: dict, w: int, h: int) -> np.ndarray:
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    dx = np.abs(xx / w - win["cx"]) - win["w"] / 2
    dy = np.abs(yy / h - win["cy"]) - win["h"] / 2
    return np.clip(1 - np.maximum(dx, dy) / FEATHER, 0, 1).astype(np.float32)


def code_steps() -> np.ndarray:
    """The linear size of one 8-bit code at each code value through the app's default read (BT.1886 shoulder)."""
    gc.to_sdr(np.zeros((1, 1, 3), np.float32))
    lin_t, c = gc._TABLE
    lut = np.interp(np.minimum(np.arange(257, dtype=np.float64) / 255.0, 1.0), c, lin_t)
    return (lut[1:] - lut[:-1]).astype(np.float32)


def lin_of(codes: np.ndarray) -> np.ndarray:
    gc.to_sdr(np.zeros((1, 1, 3), np.float32))
    lin_t, c = gc._TABLE
    return np.interp(codes.astype(np.float64) / 255.0, c, lin_t).astype(np.float32)


def all_pairs(preps: dict, r: int, cache: dict) -> dict:
    ks = sorted(preps)
    for t in ks:
        for k in ks:
            if k != t and abs(k - t) <= r and (t, k) not in cache:
                cache[(t, k)] = align(preps[t], preps[k])
    return cache


def shot_is_on(cache: dict) -> tuple[bool, float]:
    rh = [v[1] for v in cache.values()]
    med = float(np.median(rh)) if rh else 1.0
    return med >= SET["shot_ecc_median_min"], med


class Split:
    """S for frame after frame of one shot (call in frame order), inside `win`."""

    def __init__(self, w: int, h: int, win: dict):
        self.wm = window_mask(win, w, h)
        ys, xs = np.nonzero(self.wm > 0)
        self.box = (ys.min(), ys.max() + 1, xs.min(), xs.max() + 1)
        self.step = code_steps()
        self.prevC = self.prevB = None

    def S(self, frames: dict, codes: dict, t: int, cache: dict, neighbours) -> np.ndarray:
        y0, y1, x0, x1 = self.box
        h, w = frames[t].shape[:2]
        stack = [frames[t][y0:y1, x0:x1]]
        for k in neighbours:
            if k == t or k not in frames:
                continue
            H, cc = cache[(t, k)]
            if H is None or cc < SET["pair_ecc_min"]:
                continue
            m = cv2.warpPerspective(frames[k], H, (w, h), flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP,
                                    borderMode=cv2.BORDER_CONSTANT, borderValue=(np.nan, np.nan, np.nan))
            stack.append(m[y0:y1, x0:x1])
        st = np.stack(stack)
        L = st @ Y709
        L = np.where(np.isfinite(L), L, np.inf)
        order = np.argsort(L, axis=0)
        valid = np.isfinite(L).sum(0)
        pick = np.minimum(SET["q"], valid - 1)
        idx = np.take_along_axis(order, pick[None], 0)[0]
        base = np.take_along_axis(st, idx[None, ..., None].repeat(3, -1), 0)[0]
        base = np.minimum(np.nan_to_num(base, nan=0.0), st[0])            # never above frame t
        c8 = codes[t][y0:y1, x0:x1]
        if self.prevB is not None:                                         # hold Base where the source is still
            still = np.abs(c8.astype(np.int16) - self.prevC.astype(np.int16)).max(-1) <= SET["still_codes"]
            base = np.where(still[..., None], self.prevB, base)
        self.prevB, self.prevC = base, c8                                  # the held value as it was (no ratchet)
        S = st[0] - np.minimum(base, st[0])
        S = np.maximum(S - SET["code_step"] * self.step[c8.astype(np.int64)], 0.0)   # within one code: no evidence
        S = np.clip(S, 0, st[0])
        full = np.zeros_like(frames[t])
        full[y0:y1, x0:x1] = S * self.wm[y0:y1, x0:x1, None]
        return full

# ---------------------------------------------------------------- composites


def window_of(r: dict, w: int, h: int) -> dict:
    if not r["pane"]:
        return dict(CENTRE)
    q = np.asarray(r["pane"]["quad"], np.float64)
    x0, x1 = np.clip(q[:, 0].min(), 0, w), np.clip(q[:, 0].max(), 0, w)
    y0, y1 = np.clip(q[:, 1].min(), 0, h), np.clip(q[:, 1].max(), 0, h)
    return {"cx": float((x0 + x1) / 2 / w), "cy": float((y0 + y1) / 2 / h), "w": float(max(x1 - x0, 1) / w),
            "h": float(max(y1 - y0, 1) / h)}


def score_clip(r: dict) -> dict:
    out = ITEMS / f"test_{r['id']}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    L = gc.layers(r)
    sdr = np.stack([gc.to_sdr(L["base"][i] + L["spec"][i]) for i in range(L["base"].shape[0])])
    frames = {i: lin_of(s) for i, s in enumerate(sdr)}
    codes = {i: s for i, s in enumerate(sdr)}
    H, W = L["matte"].shape
    win = window_of(r, W, H)
    cache = all_pairs({i: _prep(f) for i, f in frames.items()}, SET["radius"], {})
    on, med = shot_is_on(cache)
    sp = Split(W, H, win)
    n = len(frames)
    lum = lambda x: np.maximum(x @ Y709, 1e-6)  # noqa: E731
    e_m, e_b, change = [], [], []
    for t in range(n):
        S = sp.S(frames, codes, t, cache, range(max(0, t - SET["radius"]), min(n, t + SET["radius"] + 1))) if on \
            else np.zeros_like(frames[t])
        m, b, truth = frames[t], frames[t] - S, L["base"][t]
        if r["pane"]:
            vis = (L["matte"] > 0.5) & (L["spec"][t].max(-1) > 0.02 * np.maximum(truth.max(-1), 1e-3))
            if vis.any():
                yt = np.log2(lum(truth)[vis])
                e_m.append(float(np.abs(np.log2(lum(m)[vis]) - yt).mean()))
                e_b.append(float(np.abs(np.log2(lum(b)[vis]) - yt).mean()))
        else:
            inside = sp.wm > 0.99
            change.append(float(np.abs(np.log2(lum(b)[inside]) - np.log2(lum(m)[inside])).mean()))
    res = {"id": r["id"], "pane": bool(r["pane"]), "on": bool(on), "ecc_median": med}
    if r["pane"] and e_m:
        res.update(err_master=float(np.mean(e_m)), err_base=float(np.mean(e_b)))
    elif not r["pane"]:
        res.update(change_inside=float(np.mean(change)))
    ITEMS.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def summary(rows: list[dict]) -> dict:
    pane = [r for r in rows if r["pane"] and "err_master" in r]
    neg = [r["change_inside"] for r in rows if not r["pane"]]
    d = np.array([p["err_base"] - p["err_master"] for p in pane])
    rng = np.random.default_rng(BOOT_SEED)
    means = d[rng.integers(0, len(d), (DRAWS, len(d)))].mean(1) if len(d) else np.zeros(1)
    em = float(np.mean([p["err_master"] for p in pane])) if pane else float("nan")
    eb = float(np.mean([p["err_base"] for p in pane])) if pane else float("nan")
    return {"clips": len(pane), "err_master": em, "err_base": eb, "mean_diff": float(d.mean()) if len(d) else float("nan"),
            "ci95": [float(np.quantile(means, 0.025)), float(np.quantile(means, 0.975))],
            "better_share": float((d < 0).mean()) if len(d) else 0.0, "ratio": eb / em if pane else float("nan"),
            "no_pane_clips": len(neg), "no_pane_change": float(np.mean(neg)) if neg else 0.0,
            "shots_off": sum(1 for r in rows if not r["on"])}


def load_recipes() -> list[dict]:
    return [json.loads(l) for l in RECIPES.read_text(encoding="utf-8").splitlines() if l.strip()]


def cmd_plan(a) -> int:
    if RECIPES.exists():
        print(f"{RECIPES} exists: the fresh test set is frozen")
        return 0
    gc.SEED = FRESH_SEED
    rows = [json.loads(l) for l in Path(gc.P(gc.MOVES)).read_text(encoding="utf-8").splitlines() if l.strip()]
    pool = [r for r in rows if r["split"] == "test"]
    g = gc._rng("plan", "test26b")
    order = g.permutation(len(pool))
    recipes = []
    for k in range(a.test):
        clip = pool[order[k % len(pool)]]
        others = [r for r in pool if r["scene_id"] != clip["scene_id"]]
        refl = others[int(g.integers(len(others)))]
        r = gc.make_recipe(clip, refl, k, "test")
        r["id"] = f"t26b_{k:04d}"
        recipes.append(r)
    text = "".join(json.dumps(r) + "\n" for r in recipes)
    RECIPES.write_text(text, encoding="utf-8", newline="\n")
    sha = hashlib.sha256(text.encode("utf-8")).hexdigest()
    reg = json.loads(REG.read_text(encoding="utf-8"))
    reg["frozen_test_recipes"] = {"file": str(RECIPES.relative_to(REPO)).replace("\\", "/"), "sha256": sha,
                                  "clips": len(recipes), "without_pane": sum(1 for r in recipes if not r["pane"]),
                                  "frozen": time.strftime("%Y-%m-%d %H:%M"), "before_any_score": True}
    REG.write_text(json.dumps(reg, indent=1, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
    print(f"planned {len(recipes)} fresh test clips ({sum(1 for r in recipes if not r['pane'])} without a pane), "
          f"sha256 {sha[:16]} -> {RECIPES}")
    return 0


def cmd_test(a) -> int:
    out = OUT / "test.json"
    if out.exists():
        print(f"{out} exists: the test set is scored once")
        return 0
    recipes = load_recipes()
    rec = json.loads(REG.read_text(encoding="utf-8")).get("frozen_test_recipes", {})
    if hashlib.sha256(RECIPES.read_bytes()).hexdigest() != rec.get("sha256"):
        sys.exit("the test recipes do not match the SHA-256 frozen in the registration")
    t0, rows = time.time(), []
    todo = [r for r in recipes if not (ITEMS / f"test_{r['id']}.json").exists()]
    rows = [json.loads((ITEMS / f"test_{r['id']}.json").read_text(encoding="utf-8")) for r in recipes if r not in todo]
    with ProcessPoolExecutor(max(1, a.workers)) as ex:
        for k, row in enumerate(ex.map(score_clip, todo), 1):
            rows.append(row)
            if k % 5 == 0 or k == len(todo):
                print(f"  test: {len(rows)}/{len(recipes)} clips ({time.time() - t0:.0f} s)", flush=True)
            if a.budget and time.time() - t0 > a.budget:
                print("  budget reached: run again to go on", flush=True)
                return 3
    if len(rows) < len(recipes):
        return 3
    s = summary(rows)
    OUT.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps({"settings": SET, "summary": s, "rows": rows}, indent=1), encoding="utf-8")
    print(f"test: master {s['err_master']:.3f}, Base {s['err_base']:.3f} stop, diff {s['mean_diff']:+.3f} "
          f"[{s['ci95'][0]:+.3f}, {s['ci95'][1]:+.3f}], better on {s['better_share']:.0%}; no pane {s['no_pane_change']:.3f}")
    return 0

# ---------------------------------------------------------------- flicker on the check shots


def flicker_shot(job) -> dict:
    movie, width = job
    out = ITEMS / f"flicker_{Path(movie).stem}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    from step10_flicker import Meter, frames as movie_frames
    r = SET["radius"]
    preps = {}
    for i, c8 in enumerate(movie_frames(Path(movie), width)):        # pass 1: line up the shot
        preps[i] = _prep(lin_of(c8))
    n = len(preps)
    if n < 2:
        res = {"shot": Path(movie).stem, "frames": n, "T_master": None, "T_half": None, "pass": None}
        out.write_text(json.dumps(res), encoding="utf-8")
        return res
    cache = all_pairs(preps, r, {})
    on, med = shot_is_on(cache)
    del preps
    frames, codes = {}, {}
    mt, ht = Meter(), Meter()
    sp, t = None, 0

    def step(t: int, last: int):
        nonlocal sp
        if sp is None:
            h, w = frames[t].shape[:2]
            sp = Split(w, h, CENTRE)
        S = sp.S(frames, codes, t, cache, range(t - r, min(t + r, last) + 1)) if on else np.zeros_like(frames[t])
        mt.add(codes[t], frames[t])
        ht.add(codes[t], frames[t] - 0.5 * S)
        for k in [k for k in frames if k < t - r + 1]:
            frames.pop(k)
            codes.pop(k)

    i = -1
    for i, c8 in enumerate(movie_frames(Path(movie), width)):        # pass 2: the split, frame after frame
        codes[i], frames[i] = c8, lin_of(c8)
        while t <= i - r:
            step(t, i)
            t += 1
    while t <= i:
        step(t, i)
        t += 1
    (tm, nm), (th, _) = mt.p95(), ht.p95()
    ok = None if tm is None or th is None else bool((th <= tm + 0.01) and (th <= 0.10 or tm > 0.10))
    res = {"shot": Path(movie).stem, "frames": i + 1, "on": bool(on), "ecc_median": med, "T_master": tm, "T_half": th,
           "pixels": nm, "pass": ok}
    ITEMS.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def cmd_flicker(a) -> int:
    out = OUT / "flicker.json"
    if out.exists():
        print(f"{out} exists: the check shots are scored once")
        return 0
    movies = sorted(str(p) for p in Path(a.video).iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mkv"))
    t0, shots = time.time(), []
    with ProcessPoolExecutor(max(1, a.workers)) as ex:
        for s in ex.map(flicker_shot, [(m, a.width) for m in movies]):
            shots.append(s)
            print(f"  {s['shot']}: on {s.get('on')}, T master {s['T_master']}, T 0.5 {s['T_half']} -> "
                  f"{'PASS' if s['pass'] else 'MISS' if s['pass'] is False else 'not measurable'} ({time.time() - t0:.0f} s)",
                  flush=True)
    measured = [s for s in shots if s["pass"] is not None]
    res = {"settings": SET, "shots": shots, "pass": bool(measured) and all(s["pass"] for s in measured)}
    OUT.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res, indent=1), encoding="utf-8")
    print(f"flicker: {'PASS' if res['pass'] else 'MISS'} on {len(measured)} shots")
    return 0

# ---------------------------------------------------------------- report


def cmd_report(a) -> int:
    t = json.loads((OUT / "test.json").read_text(encoding="utf-8"))
    f = json.loads((OUT / "flicker.json").read_text(encoding="utf-8"))
    s = t["summary"]
    v1_good = s["ci95"][1] < 0 and s["better_share"] >= 0.6
    v1_very = v1_good and s["better_share"] >= 0.7 and s["ratio"] <= 0.7
    v2 = s["no_pane_change"] <= 0.05
    v3 = f["pass"]
    grade = "VERY GOOD" if (v1_very and v2 and v3) else "GOOD" if (v1_good and v2 and v3) else "FAIL"
    fmt = lambda v: "-" if v is None else f"{v:.3f}"  # noqa: E731
    lines = ["# Step 26b: Reflection from the whole shot, guarded (prototype)", "",
             "Registered: configs/experiments/step26b_reflection_shot_guarded_1_5.json (settings picked on val and dev "
             "footage only); the fresh test composites and the check shots scored once.", "", f"**Grade: {grade}**", "",
             "| Gate | Result | Needed | Pass |", "|---|---|---|---|",
             f"| V1 test: Base - master, stops | {s['mean_diff']:+.3f} [{s['ci95'][0]:+.3f}, {s['ci95'][1]:+.3f}] | upper end below 0 | {s['ci95'][1] < 0} |",
             f"| V1 test: clips where Base is closer | {s['better_share']:.0%} of {s['clips']} | 60 % (very good: 70 %) | {s['better_share'] >= 0.6} |",
             f"| V1 test: Base error / master error | {s['ratio']:.2f} ({s['err_base']:.3f} / {s['err_master']:.3f}) | very good: 0.70 or less | {s['ratio'] <= 0.7} |",
             f"| V2 no-pane clips: change inside the window | {s['no_pane_change']:.3f} stop ({s['no_pane_clips']} clips) | 0.05 or less | {v2} |",
             f"| V3 flicker at 0.5 on the check shots | {sum(1 for x in f['shots'] if x['pass'])} of {sum(1 for x in f['shots'] if x['pass'] is not None)} pass | every measurable shot | {v3} |",
             "", f"Shots where the shot check left the picture alone: {s['shots_off']} test clips; check shots: "
             f"{', '.join(x['shot'] for x in f['shots'] if x.get('on') is False) or 'none'}.", "",
             "For comparison: Step 26 (10 Dec, its own fresh set): Base 0.369 against 0.540, closer on 94 %, no-pane 0.044, "
             "flicker passed on 7 of 10. The shipped 1.5 split (Step 24): Base 0.841 against 0.510, flicker 4 of 10.", "",
             "| Shot | Frames | Shot check (median ECC) | T master | T 0.5 | Pass |", "|---|---:|---|---:|---:|---|"]
    lines += [f"| {x['shot']} | {x['frames']} | {'on' if x.get('on') else 'off'} ({fmt(x.get('ecc_median'))}) | "
              f"{fmt(x['T_master'])} | {fmt(x['T_half'])} | {x['pass']} |" for x in f["shots"]]
    (OUT / "reflection_shot.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    (OUT / "verdict.json").write_text(json.dumps({"grade": grade, "v1_good": v1_good, "v1_very": v1_very, "v2": v2,
                                                  "v3": v3}, indent=1), encoding="utf-8")
    print("\n".join(lines))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("plan", "test", "flicker", "report"))
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--test", type=int, default=60)
    ap.add_argument("--budget", type=float, default=0.0, help="stop after this many seconds (resume later)")
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--width", type=int, default=960)
    ap.add_argument("--path-map", action="append", default=[])
    a = ap.parse_args(argv)
    gc.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    return {"plan": cmd_plan, "test": cmd_test, "flicker": cmd_flicker, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
