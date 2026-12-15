#!/usr/bin/env python3
"""1.5 Step 26: Reflection from the whole shot (configs/experiments/step26_reflection_shot_1_5.json). A research
prototype, scored before anything is ported to the engine.

The 1.5 split (core/reflection.hpp) works one frame at a time and takes the window's smooth bright layer for the
reflection, so a bright wall behind the glass goes too, and the amount jumps between frames (Step 24's gate: Base 0.84
against the master's 0.51 stop of error; flicker past its limit on 6 of 10 check shots at 0.5).

Here a reflection is found from the shot. The frames around frame t are lined up on frame t's picture (an ECC
homography on band-passed log luminance), so what is behind the glass sits still and the reflection, which moves
unlike it, lands somewhere else in each frame. A reflection only adds light, so at each pixel of the window the q-th
darkest of the lined-up frames (by luminance) is taken for what is under the glass (never above frame t itself), the
difference is the reflection S, smoothed by sigma px. With refine, one more pass lines the frames' S up on the
reflection's own motion and takes back what the min left in Base (refine()). What does not move against the picture behind (a wall, a sky, a
lamp behind the glass) is the same in every lined-up frame and is not taken. Inside the window only:

    out = master - (1 - amount) * S

    python tools/step26_reflection_shot.py plan                    # fresh test composites (new seed), frozen once
    python tools/step26_reflection_shot.py tune  [--workers 4]     # the val composites: picks (radius, q, sigma)
    python tools/step26_reflection_shot.py test  [--workers 4]     # the fresh test composites, once, the picked set
    python tools/step26_reflection_shot.py flicker [--video D:\\video] [--workers 4]
    python tools/step26_reflection_shot.py report                  # reports/step26/reflection_shot.md
"""
from __future__ import annotations

import argparse
import itertools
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

OUT = REPO / "reports" / "step26"
COMPOSITES = Path(r"G:\datasets\corpora\rudra_reflection_composites_1_5")
FRESH = Path(r"G:\datasets\corpora\rudra_reflection_composites_step26")
FRESH_SEED = 20261210
Y709 = np.array([0.2126, 0.7152, 0.0722], np.float32)
FEATHER = 0.03
GRID = {"radius": [4, 8], "q": [0], "sigma": [0.0, 1.5], "refine": [0, 1]}
CENTRE = {"cx": 0.5, "cy": 0.5, "w": 0.4, "h": 0.4}
BOOT_SEED, DRAWS = 20261210, 10000


def lum(rgb: np.ndarray) -> np.ndarray:
    return np.maximum(rgb @ Y709, 1e-6)

# ---------------------------------------------------------------- the method


def _prep(lin: np.ndarray) -> np.ndarray:
    y = np.log2(np.maximum(lin @ Y709, 1e-4)).astype(np.float32)
    h, w = y.shape
    s = cv2.resize(y, (w // 2, h // 2), interpolation=cv2.INTER_AREA)
    return (s - cv2.GaussianBlur(s, (0, 0), 6)).astype(np.float32)


def align(ref_p: np.ndarray, mov_p: np.ndarray):
    """The homography (full size) taking frame t's coordinates to the other frame's, or None."""
    try:
        (dx, dy), _ = cv2.phaseCorrelate(ref_p.astype(np.float64), mov_p.astype(np.float64))
        warp = np.array([[1, 0, dx], [0, 1, dy], [0, 0, 1]], np.float32)
        crit = (cv2.TERM_CRITERIA_EPS | cv2.TERM_CRITERIA_COUNT, 60, 1e-5)
        _, warp = cv2.findTransformECC(ref_p, mov_p, warp, cv2.MOTION_HOMOGRAPHY, crit, None, 5)
    except cv2.error:
        return None
    S = np.diag([2.0, 2.0, 1.0]).astype(np.float32)
    return S @ warp @ np.linalg.inv(S)


def window_mask(win: dict, w: int, h: int) -> np.ndarray:
    """1 inside the window, 0 outside, a linear feather of FEATHER of the frame around it (as the app's window)."""
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    dx = np.abs(xx / w - win["cx"]) - win["w"] / 2
    dy = np.abs(yy / h - win["cy"]) - win["h"] / 2
    return np.clip(1 - np.maximum(dx, dy) / FEATHER, 0, 1).astype(np.float32)


def reflection_layers(master: list[np.ndarray], win: dict, radius: int, q: int, sigma: float,
                      warps: dict | None = None, targets: list[int] | None = None) -> tuple[list[np.ndarray], dict]:
    """S for the frames `targets` of a clip (all by default; scene-linear, H x W x 3), zero outside the window.
    `warps` caches the alignments, keyed by (t, k) frame indices of `master`."""
    n = len(master)
    h, w = master[0].shape[:2]
    wm = window_mask(win, w, h)
    ys, xs = np.nonzero(wm > 0)
    y0, y1, x0, x1 = ys.min(), ys.max() + 1, xs.min(), xs.max() + 1
    warps = {} if warps is None else warps
    preps = [None] * n
    out = []
    for t in (range(n) if targets is None else targets):
        stack = [master[t][y0:y1, x0:x1]]
        for k in range(max(0, t - radius), min(n, t + radius + 1)):
            if k == t:
                continue
            if (t, k) not in warps:
                if preps[t] is None:
                    preps[t] = _prep(master[t])
                if preps[k] is None:
                    preps[k] = _prep(master[k])
                warps[(t, k)] = align(preps[t], preps[k])
            H = warps[(t, k)]
            if H is None:
                continue
            m = cv2.warpPerspective(master[k], H, (w, h), flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP,
                                    borderMode=cv2.BORDER_CONSTANT, borderValue=(np.nan, np.nan, np.nan))
            stack.append(m[y0:y1, x0:x1])
        st = np.stack(stack)                              # (m, h', w', 3)
        L = st @ Y709
        L = np.where(np.isfinite(L), L, np.inf)
        order = np.argsort(L, axis=0)
        valid = np.isfinite(L).sum(0)
        pick = np.minimum(q, valid - 1)
        idx = np.take_along_axis(order, pick[None], 0)[0]
        base = np.take_along_axis(st, idx[None, ..., None].repeat(3, -1), 0)[0]
        base = np.minimum(np.nan_to_num(base, nan=0.0), st[0])   # never above frame t itself
        S = st[0] - base
        if sigma > 0:
            S = cv2.GaussianBlur(S, (0, 0), sigma)
        S = np.clip(S, 0, st[0])
        full = np.zeros_like(master[t])
        full[y0:y1, x0:x1] = S * wm[y0:y1, x0:x1, None]
        out.append(full)
    return out, warps


def refine(master: list[np.ndarray], S: list[np.ndarray], win: dict, radius: int) -> list[np.ndarray]:
    """One alternation: the min above leaves in Base the darkest the reflection got along its path (it moves past the
    same pixel), so S is short by that much. Lined up on the REFLECTION's own motion (ECC on S), each frame's S sees the
    same reflection where it was not short: the second largest of them (never above frame t's master, never below its
    S) is taken. Needs every frame's S."""
    n = len(master)
    h, w = master[0].shape[:2]
    wm = window_mask(win, w, h)
    ys, xs = np.nonzero(wm > 0)
    y0, y1, x0, x1 = ys.min(), ys.max() + 1, xs.min(), xs.max() + 1
    preps = [_prep(np.maximum(s, 0) + 1e-3) for s in S]
    out = []
    for t in range(n):
        stack = [S[t][y0:y1, x0:x1]]
        for k in range(max(0, t - radius), min(n, t + radius + 1)):
            if k == t:
                continue
            H = align(preps[t], preps[k])
            if H is None:
                continue
            m = cv2.warpPerspective(S[k], H, (w, h), flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP,
                                    borderMode=cv2.BORDER_CONSTANT, borderValue=(np.nan, np.nan, np.nan))
            stack.append(m[y0:y1, x0:x1])
        st = np.stack(stack)
        L = np.where(np.isfinite(st @ Y709), st @ Y709, -np.inf)
        order = np.argsort(-L, axis=0)
        valid = np.isfinite(L).sum(0)
        pick = np.minimum(1, valid - 1)
        idx = np.take_along_axis(order, pick[None], 0)[0]
        R = np.take_along_axis(st, idx[None, ..., None].repeat(3, -1), 0)[0]
        R = np.nan_to_num(R, nan=0.0)
        R = np.clip(np.maximum(R, st[0]), 0, master[t][y0:y1, x0:x1])
        full = np.zeros_like(master[t])
        full[y0:y1, x0:x1] = R * wm[y0:y1, x0:x1, None]
        out.append(full)
    return out

# ---------------------------------------------------------------- composites


def clip_layers(r: dict):
    L = gc.layers(r)
    sdr = np.stack([gc.to_sdr(L["base"][i] + L["spec"][i]) for i in range(L["base"].shape[0])])
    lin_t, c = gc._TABLE
    master = [np.interp(s.astype(np.float64) / 255.0, c, lin_t).astype(np.float32) for s in sdr]
    return L, master


def window_of(r: dict, w: int, h: int) -> dict:
    if not r["pane"]:
        return dict(CENTRE)
    q = np.asarray(r["pane"]["quad"], np.float64)
    x0, x1 = np.clip(q[:, 0].min(), 0, w), np.clip(q[:, 0].max(), 0, w)
    y0, y1 = np.clip(q[:, 1].min(), 0, h), np.clip(q[:, 1].max(), 0, h)
    return {"cx": float((x0 + x1) / 2 / w), "cy": float((y0 + y1) / 2 / h), "w": float(max(x1 - x0, 1) / w),
            "h": float(max(y1 - y0, 1) / h)}


def score_clip(job) -> dict:
    """Errors (stops of luminance, inside the visible reflection) of the master and of Base for each setting."""
    r, settings = job
    L, master = clip_layers(r)
    H, W = L["matte"].shape
    win = window_of(r, W, H)
    wm = window_mask(win, W, H)
    res = {"id": r["id"], "pane": bool(r["pane"]), "settings": {}}
    warps: dict = {}
    for key, (radius, q, sigma, ref) in settings.items():
        S, warps = reflection_layers(master, win, radius, q, sigma, warps)
        if ref:
            S = refine(master, S, win, radius)
        e_m, e_b, change = [], [], []
        for i in range(len(master)):
            m, b = master[i], master[i] - S[i]
            truth = L["base"][i]
            if r["pane"]:
                vis = (L["matte"] > 0.5) & (L["spec"][i].max(-1) > 0.02 * np.maximum(truth.max(-1), 1e-3))
                if not vis.any():
                    continue
                yt = np.log2(lum(truth)[vis])
                e_m.append(float(np.abs(np.log2(lum(m)[vis]) - yt).mean()))
                e_b.append(float(np.abs(np.log2(lum(b)[vis]) - yt).mean()))
            else:
                inside = wm > 0.99
                change.append(float(np.abs(np.log2(lum(b)[inside]) - np.log2(lum(m)[inside])).mean()))
        if r["pane"] and e_m:
            res["settings"][key] = {"err_master": float(np.mean(e_m)), "err_base": float(np.mean(e_b))}
        elif not r["pane"]:
            res["settings"][key] = {"change_inside": float(np.mean(change))}
    return res


def run_set(recipes: list[dict], settings: dict, workers: int, label: str) -> list[dict]:
    rows = []
    t0 = time.time()
    with ProcessPoolExecutor(max(1, workers)) as ex:
        for k, row in enumerate(ex.map(score_clip, [(r, settings) for r in recipes]), 1):
            rows.append(row)
            if k % 5 == 0 or k == len(recipes):
                print(f"  {label}: {k}/{len(recipes)} clips ({time.time() - t0:.0f} s)", flush=True)
    return rows


def summary(rows: list[dict], key: str) -> dict:
    pane = [r["settings"][key] for r in rows if r["pane"] and key in r["settings"]]
    neg = [r["settings"][key]["change_inside"] for r in rows if not r["pane"] and key in r["settings"]]
    d = np.array([p["err_base"] - p["err_master"] for p in pane])
    rng = np.random.default_rng(BOOT_SEED)
    means = d[rng.integers(0, len(d), (DRAWS, len(d)))].mean(1) if len(d) else np.zeros(1)
    em = float(np.mean([p["err_master"] for p in pane])) if pane else float("nan")
    eb = float(np.mean([p["err_base"] for p in pane])) if pane else float("nan")
    return {"clips": len(pane), "err_master": em, "err_base": eb, "mean_diff": float(d.mean()) if len(d) else float("nan"),
            "ci95": [float(np.quantile(means, 0.025)), float(np.quantile(means, 0.975))],
            "better_share": float((d < 0).mean()) if len(d) else 0.0, "ratio": eb / em if pane else float("nan"),
            "no_pane_clips": len(neg), "no_pane_change": float(np.mean(neg)) if neg else 0.0}


def settings_grid() -> dict:
    return {f"r{r}_q{q}_s{s:g}_f{f}": (r, q, s, f)
            for r, q, s, f in itertools.product(GRID["radius"], GRID["q"], GRID["sigma"], GRID["refine"])}


def cmd_plan(a) -> int:
    rec = FRESH / "recipes_test.jsonl"
    if rec.exists():
        print(f"{rec} exists: the fresh test set is frozen")
        return 0
    gc.SEED = FRESH_SEED
    rows = [json.loads(l) for l in Path(gc.P(gc.MOVES)).read_text(encoding="utf-8").splitlines() if l.strip()]
    pool = [r for r in rows if r["split"] == "test"]
    g = gc._rng("plan", "test26")
    order = g.permutation(len(pool))
    recipes = []
    for k in range(a.test):
        clip = pool[order[k % len(pool)]]
        others = [r for r in pool if r["scene_id"] != clip["scene_id"]]
        refl = others[int(g.integers(len(others)))]
        r = gc.make_recipe(clip, refl, k, "test")
        r["id"] = f"t26_{k:04d}"
        recipes.append(r)
    FRESH.mkdir(parents=True, exist_ok=True)
    rec.write_text("".join(json.dumps(r) + "\n" for r in recipes), encoding="utf-8")
    print(f"planned {len(recipes)} fresh test clips ({sum(1 for r in recipes if not r['pane'])} without a pane) -> {rec}")
    return 0


def load(path: Path, split: str | None = None) -> list[dict]:
    rs = [json.loads(l) for l in path.read_text(encoding="utf-8").splitlines() if l.strip()]
    return [r for r in rs if split is None or r["split"] == split]


def cmd_tune(a) -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    val = load(COMPOSITES / "recipes.jsonl", "val")
    if a.limit:
        val = val[: a.limit]
    grid = settings_grid()
    rows = run_set(val, grid, a.workers, "val")
    table = {k: summary(rows, k) for k in grid}
    best = min(table, key=lambda k: table[k]["mean_diff"])
    (OUT / "tune.json").write_text(json.dumps({"grid": GRID, "summary": table, "picked": best, "picked_settings": grid[best],
                                               "rows": rows}, indent=1), encoding="utf-8")
    for k, s in table.items():
        print(f"  {k}: master {s['err_master']:.3f}, Base {s['err_base']:.3f} stop ({s['mean_diff']:+.3f}), better on "
              f"{s['better_share']:.0%}; no pane {s['no_pane_change']:.3f}")
    print(f"picked on val: {best}")
    return 0


def cmd_test(a) -> int:
    tune = json.loads((OUT / "tune.json").read_text(encoding="utf-8"))
    out = OUT / "test.json"
    if out.exists() and not a.limit:
        print(f"{out} exists: the test set is scored once")
        return 0
    key, setting = tune["picked"], tuple(tune["picked_settings"])
    test = load(FRESH / "recipes_test.jsonl")
    if a.limit:
        test = test[: a.limit]
    rows = run_set(test, {key: setting}, a.workers, "test")
    s = summary(rows, key)
    (OUT / ("test_smoke.json" if a.limit else "test.json")).write_text(
        json.dumps({"picked": key, "settings": setting, "summary": s, "rows": rows}, indent=1), encoding="utf-8")
    print(f"test ({key}): master {s['err_master']:.3f}, Base {s['err_base']:.3f} stop, diff {s['mean_diff']:+.3f} "
          f"[{s['ci95'][0]:+.3f}, {s['ci95'][1]:+.3f}], better on {s['better_share']:.0%}; no pane {s['no_pane_change']:.3f}")
    return 0

# ---------------------------------------------------------------- flicker on the check shots


def flicker_shot(job) -> dict:
    movie, width, setting = job
    from step10_flicker import Meter, frames as movie_frames
    codes = list(movie_frames(Path(movie), width))
    if len(codes) < 2:
        return {"shot": Path(movie).stem, "frames": len(codes), "T_master": None, "T_half": None, "pass": None}
    gc.to_sdr(np.zeros((1, 1, 3), np.float32))   # builds the read table in this process
    lin_t, c = gc._TABLE
    master = [np.interp(f.astype(np.float64) / 255.0, c, lin_t).astype(np.float32) for f in codes]
    radius, q, sigma, ref = setting
    n = len(master)
    # Overlapping chunks of 2 x radius + 1 frames, a stride of radius + 1: each frame takes S from the chunk whose
    # middle it is nearest (the whole-clip method, with each frame seeing its own neighbours on both sides).
    size, stride = 2 * radius + 1, radius + 1
    best: dict[int, tuple[float, np.ndarray]] = {}
    starts = list(range(0, max(n - size, 0) + 1, stride))
    if starts[-1] + size < n:
        starts.append(n - size)
    for c0 in starts:
        chunk = master[c0:c0 + size]
        S, _ = reflection_layers(chunk, CENTRE, radius, q, sigma)
        if ref:
            S = refine(chunk, S, CENTRE, radius)
        mid = (len(chunk) - 1) / 2
        for i, s in enumerate(S):
            d = abs(i - mid)
            if c0 + i not in best or d < best[c0 + i][0]:
                best[c0 + i] = (d, s)
    mt, ht = Meter(), Meter()
    for t in range(n):
        mt.add(codes[t], master[t])
        ht.add(codes[t], master[t] - 0.5 * best[t][1])
    (tm, nm), (th, _) = mt.p95(), ht.p95()
    ok = None if tm is None or th is None else (th <= tm + 0.01) and (th <= 0.10 or tm > 0.10)
    return {"shot": Path(movie).stem, "frames": n, "T_master": tm, "T_half": th, "pixels": nm, "pass": ok}


def cmd_flicker(a) -> int:
    tune = json.loads((OUT / "tune.json").read_text(encoding="utf-8"))
    setting = tuple(tune["picked_settings"])
    gc.to_sdr(np.zeros((1, 1, 3), np.float32))   # builds the read table
    movies = sorted(str(p) for p in Path(a.video).iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mkv"))
    shots = []
    with ProcessPoolExecutor(max(1, a.workers)) as ex:
        for s in ex.map(flicker_shot, [(m, a.width, setting) for m in movies]):
            shots.append(s)
            print(f"  {s['shot']}: T master {s['T_master']}, T 0.5 {s['T_half']} -> "
                  f"{'PASS' if s['pass'] else 'MISS' if s['pass'] is False else 'not measurable'}", flush=True)
    measured = [s for s in shots if s["pass"] is not None]
    res = {"setting": setting, "shots": shots, "pass": bool(measured) and all(s["pass"] for s in measured)}
    (OUT / "flicker.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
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
    lines = ["# Step 26: Reflection from the whole shot (prototype)", "",
             "Registered: configs/experiments/step26_reflection_shot_1_5.json. Settings picked on the val composites "
             f"({t['picked']}); the fresh test composites scored once.", "",
             f"**Grade: {grade}**", "",
             "| Gate | Result | Needed | Pass |", "|---|---|---|---|",
             f"| V1 test: Base - master, stops | {s['mean_diff']:+.3f} [{s['ci95'][0]:+.3f}, {s['ci95'][1]:+.3f}] | upper end below 0 | {s['ci95'][1] < 0} |",
             f"| V1 test: clips where Base is closer | {s['better_share']:.0%} of {s['clips']} | 60 % (very good: 70 %) | {s['better_share'] >= 0.6} |",
             f"| V1 test: Base error / master error | {s['ratio']:.2f} ({s['err_base']:.3f} / {s['err_master']:.3f}) | very good: 0.70 or less | {s['ratio'] <= 0.7} |",
             f"| V2 no-pane clips: change inside the window | {s['no_pane_change']:.3f} stop ({s['no_pane_clips']} clips) | 0.05 or less | {v2} |",
             f"| V3 flicker at 0.5 on the check shots | {sum(1 for x in f['shots'] if x['pass'])} of {sum(1 for x in f['shots'] if x['pass'] is not None)} pass | every measurable shot | {v3} |",
             "", "For comparison, the shipped 1.5 split (Step 24, 6 Dec, old test set): Base 0.841 against the master's 0.510 stop, "
             "better on 8 of 50; no-pane change 0.546 stop; flicker missed on 6 of 10.", "",
             "| Shot | Frames | T master | T 0.5 | Pass |", "|---|---:|---:|---:|---|"]
    fmt = lambda v: "-" if v is None else f"{v:.3f}"
    lines += [f"| {x['shot']} | {x['frames']} | {fmt(x['T_master'])} | {fmt(x['T_half'])} | {x['pass']} |" for x in f["shots"]]
    (OUT / "reflection_shot.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    (OUT / "verdict.json").write_text(json.dumps({"grade": grade, "v1_good": v1_good, "v1_very": v1_very, "v2": v2, "v3": v3},
                                                 indent=1), encoding="utf-8")
    print("\n".join(lines))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("plan", "tune", "test", "flicker", "report"))
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--test", type=int, default=60)
    ap.add_argument("--limit", type=int, default=0, help="smoke: only this many clips")
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--width", type=int, default=960)
    ap.add_argument("--path-map", action="append", default=[])
    a = ap.parse_args(argv)
    gc.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    return {"plan": cmd_plan, "tune": cmd_tune, "test": cmd_test, "flicker": cmd_flicker, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
