#!/usr/bin/env python3
"""Step 26c: Reflection from the whole shot, guarded, leaving real windows alone (research prototype).

Step 26b (GOOD on its gate, 11 Dec) still changed real windows with no glass by 0.08-0.58 stop: it removed film
grain (the darkest of n noisy frames sits under their mean) and things that move unlike the background. 26c adds,
before Base is held:
  noise    S that the shot's own noise could leave is no evidence: per brightness, the noise is measured outside the
           window (where there is no glass) as a median per-pixel spread of the lined-up frames; S, smoothed (2 px),
           is kept only above 6 x that noise
  occlude  an opaque mover hides the background, so a false S carries Base's fine detail in reverse; S is kept by
           a weight from the local correlation of S's and Base's fine detail (-0.4 -> 0, -0.1 -> 1)
Everything else is Step 26b's (radius 8, second darkest, pair 0.5, shot check 0.8, hold Base, one code step).

Commands, each scored once: plan (fresh test composites, frozen), test (V1, V2), check (V3 and V4 on the check
shots), report. Settings were picked on the Step 24 val composites and six Netflix Open Content clips only.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO))
import step26b_reflection_shot as b  # noqa: E402

gc = b.gc
Y = b.Y709
REG = REPO / "configs" / "experiments" / "step26c_reflection_shot_quiet_1_5.json"
RECIPES = REPO / "configs" / "step26c_reflection_test_recipes.jsonl"
OUT = REPO / "reports" / "step26c"
ITEMS = OUT / "items"
FRESH_SEED = 20261212
BOOT_SEED, DRAWS = 20261212, 10000
P = {"r": 8, "q": 1, "pair_min": 0.5, "shot_min": 0.8, "codestep": 1.0, "still": 2, "align_outside": 0, "force": 0,
     "occ": 1, "occ_hp": 3.0, "occ_win": 15, "occ_c0": -0.4, "occ_c1": -0.1, "occ_c2": None, "occ_c3": None,
     "occ_tex": 0.02, "occ_flat": 1.0, "occ_blur": 2.0, "gate_min": None,
     "noise_k": 6.0, "noise_pct": 50, "noise_src": "out", "noise_blur": 2.0}
V4_MAX = 0.05

# ---------------------------------------------------------------- the method (as tmp/r26c/r26c.py, dev harness)


def outside_mask(win, w, h, margin=0.02):
    """At prep size (half): 1 outside the window grown by the feather and a margin; None if under 20 % is outside."""
    wm = b.window_mask({**win, "w": win["w"] + 2 * margin, "h": win["h"] + 2 * margin}, w // 2, h // 2)
    m = (wm <= 0).astype(np.uint8)
    return m if m.mean() >= 0.2 else None


def align_m(ref_p, mov_p, mask):
    try:
        (dx, dy), _ = cv2.phaseCorrelate(ref_p.astype(np.float64), mov_p.astype(np.float64))
        warp = np.array([[1, 0, dx], [0, 1, dy], [0, 0, 1]], np.float32)
        crit = (cv2.TERM_CRITERIA_EPS | cv2.TERM_CRITERIA_COUNT, 60, 1e-5)
        cc, warp = cv2.findTransformECC(ref_p, mov_p, warp, cv2.MOTION_HOMOGRAPHY, crit, mask, 5)
    except cv2.error:
        return None, 0.0
    S = np.diag([2.0, 2.0, 1.0]).astype(np.float32)
    return (S @ warp @ np.linalg.inv(S)).astype(np.float32), float(cc)


def pairs(preps, r, mask, cache):
    ks = sorted(preps)
    for t in ks:
        for k in ks:
            if k != t and abs(k - t) <= r and (t, k) not in cache:
                cache[(t, k)] = align_m(preps[t], preps[k], mask)
    return cache


def occ_weight(P, S, base):
    """(per-pixel weight 0..1, the S-energy-weighted mean correlation over textured Base, S energy share there)."""
    yS, yB = (S @ Y).astype(np.float32), (base @ Y).astype(np.float32)
    hS = yS - cv2.GaussianBlur(yS, (0, 0), P["occ_hp"])
    hB = yB - cv2.GaussianBlur(yB, (0, 0), P["occ_hp"])
    k = (P["occ_win"], P["occ_win"])
    bx = lambda a: cv2.boxFilter(a, -1, k)  # noqa: E731
    mS, mB = bx(hS), bx(hB)
    vS = np.maximum(bx(hS * hS) - mS * mS, 0)
    vB = np.maximum(bx(hB * hB) - mB * mB, 0)
    corr = (bx(hS * hB) - mS * mB) / np.sqrt(vS * vB + 1e-14)
    tex = np.sqrt(vB) / np.maximum(cv2.GaussianBlur(yB, (0, 0), 6), 1e-4)
    textured = tex >= P["occ_tex"]
    w = np.clip((corr - P["occ_c0"]) / (P["occ_c1"] - P["occ_c0"]), 0, 1)
    if P["occ_c2"] is not None:   # also S that follows Base's detail: what lining up and interpolation leave, parallax
        w = np.minimum(w, np.clip((P["occ_c3"] - corr) / (P["occ_c3"] - P["occ_c2"]), 0, 1))
    w = np.where(textured, w, P["occ_flat"])
    w = cv2.GaussianBlur(w.astype(np.float32), (0, 0), P["occ_blur"])
    e = vS * textured
    ce = float((corr * e).sum() / max(e.sum(), 1e-20)) if e.sum() > 0 else float("nan")
    share = float(e.sum() / max(vS.sum(), 1e-20))
    return w, ce, share


EDGES = np.linspace(-14, 1, 31)


def noise_curve(L, valid, lb, pct):
    """Per brightness bin (log2 luminance of Base): a low percentile of the per-pixel spread of the lined-up frames'
    luminance (interquartile range / 1.35), interpolated across empty bins; None without enough pixels."""
    o = np.sort(L, 0)
    vq = np.maximum(valid - 1, 0)
    q25 = np.take_along_axis(o, (vq // 4)[None], 0)[0]
    q75 = np.take_along_axis(o, (vq * 3 // 4)[None], 0)[0]
    spread = np.where(valid >= 5, (q75 - q25) / 1.35, np.nan)
    bins = np.clip(np.digitize(lb, EDGES), 0, len(EDGES))
    sig = np.full(len(EDGES) + 1, np.nan)
    for k in np.unique(bins):
        v = spread[bins == k]
        v = v[np.isfinite(v)]
        if v.size >= 50:
            sig[k] = np.percentile(v, pct)
    ok = np.isfinite(sig)
    if not ok.any():
        return None
    return np.interp(np.arange(len(sig)), np.nonzero(ok)[0], sig[ok])


class ShotSplit:
    def __init__(self, P, win, w, h, cache, on):
        self.P, self.cache, self.on = P, cache, on
        self.wm = b.window_mask(win, w, h)
        ys, xs = np.nonzero(self.wm > 0)
        self.box = (ys.min(), ys.max() + 1, xs.min(), xs.max() + 1)
        self.step = b.code_steps()
        self.frames, self.codes = {}, {}
        self.next = 0
        self.prevB = self.prevC = None
        self.corr = []   # per frame: S-energy-weighted correlation, energy share over textured Base
        self.out_idx, self.sig_curve = None, None

    def raw(self, t, last):
        """Frame t inside the box, and the q-th darkest lined-up frame (never above frame t)."""
        P, (y0, y1, x0, x1) = self.P, self.box
        h, w = self.frames[t].shape[:2]
        stack = [self.frames[t][y0:y1, x0:x1]]
        for k in range(t - P["r"], min(t + P["r"], last) + 1):
            if k == t or k not in self.frames:
                continue
            H, cc = self.cache[(t, k)]
            if H is None or cc < P["pair_min"]:
                continue
            m = cv2.warpPerspective(self.frames[k], H, (w, h), flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP,
                                    borderMode=cv2.BORDER_CONSTANT, borderValue=(np.nan, np.nan, np.nan))
            stack.append(m[y0:y1, x0:x1])
        st = np.stack(stack)
        L = st @ Y
        L = np.where(np.isfinite(L), L, np.inf)
        if self.P["noise_k"] and self.P["noise_src"] == "out":
            self.sig_curve = self.noise_outside(t, last)
        order = np.argsort(L, 0)
        valid = np.isfinite(L).sum(0)
        idx = np.take_along_axis(order, np.minimum(self.P["q"], valid - 1)[None], 0)[0]
        base = np.take_along_axis(st, idx[None, ..., None].repeat(3, -1), 0)[0]
        base = np.minimum(np.nan_to_num(base, nan=0.0), st[0])
        if self.P["noise_k"]:
            # The shot's own noise: per pixel, the spread of the lined-up frames' luminance (interquartile / 1.35);
            # per brightness, a low percentile of it over the window (most pixels hold noise only). S that the noise
            # alone would leave (the darkest of n noisy samples sits below their mean) is no evidence of a reflection.
            lb = np.log2(np.maximum(base @ Y, 1e-5))
            bins = np.clip(np.digitize(lb, EDGES), 0, len(EDGES))
            sig = self.sig_curve if self.P["noise_src"] == "out" else noise_curve(L, valid, lb, self.P["noise_pct"])
            if sig is not None:
                thr = self.P["noise_k"] * sig[bins]
                S = st[0] - base
                ys = np.maximum(S @ Y, 1e-12)
                if self.P["noise_blur"] > 0:   # decided on S smoothed: noise averages out, a reflection's area does not
                    ys = np.maximum(cv2.GaussianBlur(ys.astype(np.float32), (0, 0), self.P["noise_blur"]), 1e-12)
                keep = np.clip(np.maximum(ys - thr, 0) / ys, 0, 1)
                base = st[0] - S * keep[..., None]
        return st[0], base

    def noise_outside(self, t, last):
        """The noise curve from outside the window (where there is no glass): every 3rd pixel there, frame t and its
        lined-up neighbours, the same rule as inside."""
        P = self.P
        if self.out_idx is None:
            yy, xx = np.nonzero((self.wm <= 0)[::3, ::3])
            self.out_idx = (yy * 3, xx * 3)
        oy, ox = self.out_idx
        if oy.size < 1000:
            return None
        h, w = self.frames[t].shape[:2]
        rows = [self.frames[t][oy, ox] @ Y]
        for k in range(t - P["r"], min(t + P["r"], last) + 1):
            if k == t or k not in self.frames:
                continue
            H, cc = self.cache[(t, k)]
            if H is None or cc < P["pair_min"]:
                continue
            # the warp at the sampled pixels only: where frame t's pixel lands in frame k
            Hd = H.astype(np.float64)
            X = Hd[0, 0] * ox + Hd[0, 1] * oy + Hd[0, 2]
            Yc = Hd[1, 0] * ox + Hd[1, 1] * oy + Hd[1, 2]
            Z = Hd[2, 0] * ox + Hd[2, 1] * oy + Hd[2, 2]
            n = ox.size
            pad = (-n) % 1024                                    # remap takes maps under 32767 wide: 1024 a row
            mx = np.concatenate([X / Z, np.full(pad, -1e4)]).astype(np.float32).reshape(-1, 1024)
            my = np.concatenate([Yc / Z, np.full(pad, -1e4)]).astype(np.float32).reshape(-1, 1024)
            v = cv2.remap(self.frames[k], mx, my, cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT,
                          borderValue=(np.nan, np.nan, np.nan)).reshape(-1, 3)[:n]
            rows.append(v @ Y)
        L = np.stack(rows)
        valid = np.isfinite(L).sum(0)
        L = np.where(np.isfinite(L), L, np.inf)
        o = np.sort(L, 0)
        q = np.take_along_axis(o, np.minimum(P["q"], np.maximum(valid - 1, 0))[None], 0)[0]
        lb = np.log2(np.maximum(q, 1e-5))
        return noise_curve(L, valid, lb, P["noise_pct"])

    def split(self, t, last):
        P, (y0, y1, x0, x1) = self.P, self.box
        full = np.zeros_like(self.frames[t])
        if not self.on:
            return full
        I, base = self.raw(t, last)
        if P["occ"] or P["gate_min"] is not None:
            w, ce, share = occ_weight(P, I - base, base)
            self.corr.append((ce, share))
            if P["occ"]:
                base = I - w[..., None] * (I - base)          # the weighted S, as what is behind the glass
        c8 = self.codes[t][y0:y1, x0:x1]
        if self.prevB is not None:                            # Base held where the source is still (26b)
            still = np.abs(c8.astype(np.int16) - self.prevC.astype(np.int16)).max(-1) <= P["still"]
            base = np.where(still[..., None], self.prevB, base)
        self.prevB, self.prevC = base, c8
        S = I - np.minimum(base, I)
        S = np.maximum(S - P["codestep"] * self.step[c8.astype(np.int64)], 0.0)   # then one code step (26b)
        full[y0:y1, x0:x1] = np.clip(S, 0, I) * self.wm[y0:y1, x0:x1, None]
        return full

    def push(self, i, c8):
        self.codes[i], self.frames[i] = c8, b.lin_of(c8)
        return self._advance(i, False)

    def finish(self, last):
        return self._advance(last, True)

    def _advance(self, last, end):
        outs, r = [], self.P["r"]
        while self.next <= last and (end or self.next <= last - r):
            t = self.next
            outs.append((t, self.split(t, last)))
            self.next += 1
            for k in [k for k in self.frames if k < self.next - r]:
                self.frames.pop(k)
                self.codes.pop(k)
        return outs


def lum(x):
    return np.maximum(x @ Y, 1e-6)


def run_split(frames_codes, win, W, H, cache):
    """[(t, S)] for every frame, and whether the shot check let it run."""
    med = float(np.median([v[1] for v in cache.values()])) if cache else 1.0
    on = med >= P["shot_min"]
    sp = ShotSplit(P, win, W, H, cache, on)
    return sp, on, med

# ---------------------------------------------------------------- composites (V1, V2)


def score_clip(r: dict) -> dict:
    out = ITEMS / f"test_{r['id']}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    L = gc.layers(r)
    sdr = [gc.to_sdr(L["base"][i] + L["spec"][i]) for i in range(L["base"].shape[0])]
    H, W = L["matte"].shape
    win = b.window_of(r, W, H)
    cache = pairs({i: b._prep(b.lin_of(s)) for i, s in enumerate(sdr)}, P["r"], None, {})
    sp, on, med = run_split(None, win, W, H, cache)
    outs = []
    for i, s in enumerate(sdr):
        outs += sp.push(i, s)
    outs += sp.finish(len(sdr) - 1)
    e_m, e_b, ch = [], [], []
    for t, S in outs:
        m, truth = b.lin_of(sdr[t]), L["base"][t]
        bb = m - S
        if r["pane"]:
            vis = (L["matte"] > 0.5) & (L["spec"][t].max(-1) > 0.02 * np.maximum(truth.max(-1), 1e-3))
            if vis.any():
                yt = np.log2(lum(truth)[vis])
                e_m.append(float(np.abs(np.log2(lum(m)[vis]) - yt).mean()))
                e_b.append(float(np.abs(np.log2(lum(bb)[vis]) - yt).mean()))
        else:
            inside = sp.wm > 0.99
            ch.append(float(np.abs(np.log2(lum(bb)[inside]) - np.log2(lum(m)[inside])).mean()))
    res = {"id": r["id"], "pane": bool(r["pane"]), "on": bool(on), "ecc_median": med}
    if r["pane"] and e_m:
        res.update(err_master=float(np.mean(e_m)), err_base=float(np.mean(e_b)))
    elif not r["pane"]:
        res.update(change_inside=float(np.mean(ch)))
    ITEMS.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def summary(rows):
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


def load_recipes():
    return [json.loads(l) for l in RECIPES.read_text(encoding="utf-8").splitlines() if l.strip()]


def cmd_plan(a) -> int:
    if RECIPES.exists():
        print(f"{RECIPES} exists: the fresh test set is frozen")
        return 0
    gc.SEED = FRESH_SEED
    rows = [json.loads(l) for l in Path(gc.P(gc.MOVES)).read_text(encoding="utf-8").splitlines() if l.strip()]
    pool = [r for r in rows if r["split"] == "test"]
    g = gc._rng("plan", "test26c")
    order = g.permutation(len(pool))
    recipes = []
    for k in range(a.test):
        clip = pool[order[k % len(pool)]]
        others = [r for r in pool if r["scene_id"] != clip["scene_id"]]
        refl = others[int(g.integers(len(others)))]
        r = gc.make_recipe(clip, refl, k, "test")
        r["id"] = f"t26c_{k:04d}"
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
          f"sha256 {sha[:16]}")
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
    t0 = time.time()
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
    out.write_text(json.dumps({"settings": P, "summary": s, "rows": rows}, indent=1), encoding="utf-8")
    print(f"test: master {s['err_master']:.3f}, Base {s['err_base']:.3f}, diff {s['mean_diff']:+.3f} "
          f"[{s['ci95'][0]:+.3f}, {s['ci95'][1]:+.3f}], better on {s['better_share']:.0%}; no pane {s['no_pane_change']:.3f}")
    return 0

# ---------------------------------------------------------------- check shots (V3 flicker, V4 left alone)


def check_shot(job) -> dict:
    movie, width = job
    out = ITEMS / f"check_{Path(movie).stem}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    from step10_flicker import Meter, frames as movie_frames
    preps = {i: b._prep(b.lin_of(c8)) for i, c8 in enumerate(movie_frames(Path(movie), width))}
    n = len(preps)
    if n < 2:
        res = {"shot": Path(movie).stem, "frames": n, "T_master": None, "T_half": None, "V3": None, "V4": None}
        out.write_text(json.dumps(res), encoding="utf-8")
        return res
    h2, w2 = next(iter(preps.values())).shape
    cache = pairs(preps, P["r"], None, {})
    del preps
    sp, on, med = run_split(None, b.CENTRE, w2 * 2, h2 * 2, cache)
    mt, ht, codes, ch, big = Meter(), Meter(), {}, [], []

    def take(outs):
        for t, S in outs:
            c8 = codes.pop(t)
            I = b.lin_of(c8)
            mt.add(c8, I)
            ht.add(c8, I - 0.5 * S)
            inside = sp.wm > 0.99
            d = np.abs(np.log2(lum(I - S)[inside]) - np.log2(lum(I)[inside]))
            ch.append(float(d.mean()))
            big.append(float((d > 0.1).mean()))
    i = -1
    for i, c8 in enumerate(movie_frames(Path(movie), width)):
        if sp.frames == {} and i == 0 and (c8.shape[1] != w2 * 2 or c8.shape[0] != h2 * 2):
            sp = ShotSplit(P, b.CENTRE, c8.shape[1], c8.shape[0], cache, on)
        codes[i] = c8
        take(sp.push(i, c8))
    take(sp.finish(i))
    (tm, nm), (th, _) = mt.p95(), ht.p95()
    v3 = None if tm is None or th is None else bool((th <= tm + 0.01) and (th <= 0.10 or tm > 0.10))
    v4c = float(np.mean(ch)) if ch else 0.0
    res = {"shot": Path(movie).stem, "frames": i + 1, "on": bool(on), "ecc_median": med, "T_master": tm, "T_half": th,
           "pixels": nm, "V3": v3, "V4_change": v4c, "V4_share_over_0.1": float(np.mean(big)) if big else 0.0,
           "V4": (v4c <= V4_MAX) if on else None}
    ITEMS.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def cmd_check(a) -> int:
    out = OUT / "check.json"
    if out.exists():
        print(f"{out} exists: the check shots are scored once")
        return 0
    movies = sorted(str(p) for p in Path(a.video).iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mkv"))
    t0, shots = time.time(), []
    todo = [m for m in movies if not (ITEMS / f"check_{Path(m).stem}.json").exists()]
    shots = [json.loads((ITEMS / f"check_{Path(m).stem}.json").read_text(encoding="utf-8")) for m in movies if m not in todo]
    with ProcessPoolExecutor(max(1, a.workers)) as ex:
        for s in ex.map(check_shot, [(m, a.width) for m in todo]):
            shots.append(s)
            print(f"  {s['shot']}: on {s.get('on')}, V3 {s['V3']}, V4 change {s.get('V4_change')} ({time.time() - t0:.0f} s)",
                  flush=True)
            if a.budget and time.time() - t0 > a.budget:
                print("  budget reached: run again to go on", flush=True)
                return 3
    if len(shots) < len(movies):
        return 3
    m3 = [s for s in shots if s["V3"] is not None]
    m4 = [s for s in shots if s.get("V4") is not None]
    res = {"settings": P, "shots": sorted(shots, key=lambda s: s["shot"]),
           "V3": bool(m3) and all(s["V3"] for s in m3), "V4": all(s["V4"] for s in m4)}
    OUT.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res, indent=1), encoding="utf-8")
    print(f"check: V3 {'PASS' if res['V3'] else 'MISS'} ({len(m3)} measurable), V4 {'PASS' if res['V4'] else 'MISS'} "
          f"({len(m4)} where it runs)")
    return 0

# ---------------------------------------------------------------- report


def cmd_report(a) -> int:
    t = json.loads((OUT / "test.json").read_text(encoding="utf-8"))
    c = json.loads((OUT / "check.json").read_text(encoding="utf-8"))
    s = t["summary"]
    v1_good = s["ci95"][1] < 0 and s["better_share"] >= 0.6
    v1_very = v1_good and s["better_share"] >= 0.7 and s["ratio"] <= 0.7
    v2 = s["no_pane_change"] <= 0.05
    v3, v4 = c["V3"], c["V4"]
    grade = "VERY GOOD" if (v1_very and v2 and v3 and v4) else "GOOD" if (v1_good and v2 and v3 and v4) else "FAIL"
    fmt = lambda v: "-" if v is None else f"{v:.3f}"  # noqa: E731
    lines = ["# Step 26c: Reflection from the whole shot, leaving real windows alone (prototype)", "",
             "Registered: configs/experiments/step26c_reflection_shot_quiet_1_5.json (settings picked on val and dev "
             "footage only); the fresh test composites and the check shots scored once.", "", f"**Grade: {grade}**", "",
             "| Gate | Result | Needed | Pass |", "|---|---|---|---|",
             f"| V1 test: Base - master, stops | {s['mean_diff']:+.3f} [{s['ci95'][0]:+.3f}, {s['ci95'][1]:+.3f}] | upper end below 0 | {s['ci95'][1] < 0} |",
             f"| V1 test: clips where Base is closer | {s['better_share']:.0%} of {s['clips']} | 60 % (very good: 70 %) | {s['better_share'] >= 0.6} |",
             f"| V1 test: Base error / master error | {s['ratio']:.2f} ({s['err_base']:.3f} / {s['err_master']:.3f}) | very good: 0.70 or less | {s['ratio'] <= 0.7} |",
             f"| V2 no-pane clips: change inside the window | {s['no_pane_change']:.3f} stop ({s['no_pane_clips']} clips) | 0.05 or less | {v2} |",
             f"| V3 flicker at 0.5 on the check shots | {sum(1 for x in c['shots'] if x['V3'])} of {sum(1 for x in c['shots'] if x['V3'] is not None)} pass | every measurable shot | {v3} |",
             f"| V4 real windows left alone (check shots where it runs) | {sum(1 for x in c['shots'] if x.get('V4'))} of {sum(1 for x in c['shots'] if x.get('V4') is not None)} | mean change 0.05 stop or less on each | {v4} |",
             "", f"Test clips left alone by the shot check: {s['shots_off']}.", "",
             "| Shot | Frames | Shot check (median ECC) | T master | T 0.5 | V3 | Window change | Over 0.1 | V4 |",
             "|---|---:|---|---:|---:|---|---:|---:|---|"]
    lines += [f"| {x['shot']} | {x['frames']} | {'on' if x.get('on') else 'off'} ({fmt(x.get('ecc_median'))}) | "
              f"{fmt(x['T_master'])} | {fmt(x['T_half'])} | {x['V3']} | {fmt(x.get('V4_change'))} | "
              f"{x.get('V4_share_over_0.1', 0):.0%} | {x.get('V4')} |" for x in c["shots"]]
    (OUT / "reflection_shot.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    (OUT / "verdict.json").write_text(json.dumps({"grade": grade, "v1_good": v1_good, "v1_very": v1_very, "v2": v2,
                                                  "v3": v3, "v4": v4}, indent=1), encoding="utf-8")
    print("\n".join(lines))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("plan", "test", "check", "report"))
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--test", type=int, default=60)
    ap.add_argument("--budget", type=float, default=0.0, help="stop after this many seconds (resume later)")
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--width", type=int, default=960)
    ap.add_argument("--path-map", action="append", default=[])
    a = ap.parse_args(argv)
    gc.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    return {"plan": cmd_plan, "test": cmd_test, "check": cmd_check, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
