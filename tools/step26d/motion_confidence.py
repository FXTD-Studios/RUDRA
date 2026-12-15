#!/usr/bin/env python3
"""Step 26d, Experiment 1: motion-aware alignment and per-pixel reflection confidence (research prototype).

Step 26d is the motion-aware design asked for as "Reflection 26c" (the name Step 26c is taken by the scored 'quiet'
run of 11 Dec, configs/experiments/step26c_reflection_shot_quiet_1_5.json). Nothing here touches the app, Step 24,
26, 26b or 26c, or any frozen test set. Development data only (see reports/step26d/EXPERIMENT_PLAN.md).

What it measures
  motion  four ways to bring a neighbour k onto frame t, at half size (480 x 270):
            H_ecc   Step 26b's global ECC homography on band-passed log luminance
            H_feat  a homography from tracked corners (Shi-Tomasi + pyramidal LK, RANSAC): robust to movers
            F_dis   dense optical flow (OpenCV DIS, medium preset) on the luma codes, with a forward-backward check
            hybrid  H_feat as the background's motion, F_dis where it is reliable and explains the change better
          composites (Base known): how far the warped TRUE Base of k is from the true Base of t (only the Base
          layer's motion matters for a split); real footage: the share of pixels whose change is not explained
          beyond the shot's own noise
  confidence  per pixel and frame, C in [0, 1]: evidence that the change at x belongs to a second, transparent layer.
          Each neighbour k is one observation of x, put in one class:
            static      after the background's motion (H_feat) the change is within noise: no evidence either way
            scene       the change is NOT within noise after H_feat, but one reliable dense motion explains it (a
                        mover, parallax, a waving flag): one layer, real scene motion -> protect
            invalid     the dense motion fails its forward-backward check (occlusion, disocclusion, fire, failure)
                        -> protect (the observation cannot be trusted)
            two-layer   reliable dense motion, yet neither it nor the background's motion explains the change:
                        what a transparent layer moving unlike the background leaves -> evidence
          C = ramp(two-layer share) x (1 - ramp(scene + invalid share)), smoothed, at full size
  use     Step 26b's own S, kept only where C says so (S x C): how much of 26b's removal on composites is kept, and
          how much of 26b's change to real windows without glass goes

The thresholds below were set by reasoning before any measurement and are recorded with every result.

    python tools/step26d/motion_confidence.py comp   --split val [--items val_0001 ...] [--workers 4]
    python tools/step26d/motion_confidence.py real   --movie PATH [--hybrid N]          (N synthetic reflections)
    python tools/step26d/motion_confidence.py summ                                       -> reports/step26d/exp1/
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

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import step26b_reflection_shot as b  # noqa: E402

gc = b.gc
Y = b.Y709
OUT = REPO / "reports" / "step26d" / "exp1"
MNT = os.path.expanduser("~/mnt")
MAPS = [("G:\\datasets\\corpora\\rudra_1_5_mix2", MNT + "/rudra_1_5_mix2"),
        ("G:\\datasets\\corpora\\rudra_reflection_composites_1_5", MNT + "/rudra_reflection_composites_1_5")]
# v2 (11 Dec, after one dev diagnostic sheet, FoodMarket t24, showed two-layer evidence along sharp edges): v1 counted
# a change that the dense flow explains with a sub-pixel shift (under motion_min_px from the background's motion) as
# two-layer evidence. One reliable motion explaining the change is ONE layer, whatever its size: it is now "static"
# (aligned by a local refinement) below motion_min_px and "scene" above. A gradient allowance (align_px) was tried on
# the synthetic tests and rejected: on texture it hides a real transparent layer (inner C 0.73 -> 0.27); it stays 0.
# v1's results are kept under reports/step26d/exp1/v1/.
SET = {"version": 2, "radius": 8, "tau": 3.5, "align_px": 0.0, "fb_max_px": 1.0, "motion_min_px": 0.5, "smooth_px": 1.0,
       "two_lo": 0.15, "two_hi": 0.35, "protect_max": 0.25, "c_blur_px": 2.0,
       "feat_max": 800, "feat_quality": 0.005, "feat_min_dist": 6, "ransac_px": 1.0}
SET_SHA = hashlib.sha256(json.dumps(SET, sort_keys=True).encode()).hexdigest()[:16]
ESTIMATORS = ("H_ecc", "H_feat", "F_dis", "hybrid")

# ---------------------------------------------------------------- motion


def half(a: np.ndarray) -> np.ndarray:
    h, w = a.shape[:2]
    return cv2.resize(a, (w // 2, h // 2), interpolation=cv2.INTER_AREA)


def luma8(c8: np.ndarray) -> np.ndarray:
    """Half-size luma codes (8-bit): what the dense flow and the corner tracker see."""
    y = c8.astype(np.float32) @ np.float32([0.2126, 0.7152, 0.0722])
    return np.clip(np.round(half(y)), 0, 255).astype(np.uint8)


def h_ecc_half(prep_t, prep_k):
    """Step 26b's alignment (its own function), as a half-size homography taking t's coordinates to k's."""
    H, cc = b.align(prep_t, prep_k)
    if H is None:
        return None, cc
    D = np.diag([2.0, 2.0, 1.0]).astype(np.float64)
    return (np.linalg.inv(D) @ H.astype(np.float64) @ D), cc


def h_feat(g_t: np.ndarray, g_k: np.ndarray):
    """Homography t -> k from corners tracked with pyramidal LK (both ways), RANSAC; (H, inlier share) or (None, 0)."""
    p = cv2.goodFeaturesToTrack(g_t, SET["feat_max"], SET["feat_quality"], SET["feat_min_dist"])
    if p is None or len(p) < 12:
        return None, 0.0
    q, st, _ = cv2.calcOpticalFlowPyrLK(g_t, g_k, p, None, winSize=(21, 21), maxLevel=4)
    pb, st2, _ = cv2.calcOpticalFlowPyrLK(g_k, g_t, q, None, winSize=(21, 21), maxLevel=4)
    ok = (st[:, 0] == 1) & (st2[:, 0] == 1) & (np.linalg.norm((pb - p)[:, 0], axis=1) < 0.5)
    if ok.sum() < 12:
        return None, 0.0
    H, inl = cv2.findHomography(p[ok], q[ok], cv2.RANSAC, SET["ransac_px"])
    if H is None:
        return None, 0.0
    return H.astype(np.float64), float(inl.mean())


_DIS = None


def dis(g_a: np.ndarray, g_b: np.ndarray) -> np.ndarray:
    """Flow a -> b: a(x) ~ b(x + F(x))."""
    global _DIS
    if _DIS is None:
        _DIS = cv2.DISOpticalFlow_create(cv2.DISOPTICAL_FLOW_PRESET_MEDIUM)
    return _DIS.calc(g_a, g_b, None)


_GRID = {}


def grid(h: int, w: int):
    if (h, w) not in _GRID:
        yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
        _GRID[(h, w)] = (xx, yy)
    return _GRID[(h, w)]


def h_map(H: np.ndarray, h: int, w: int):
    xx, yy = grid(h, w)
    X = H[0, 0] * xx + H[0, 1] * yy + H[0, 2]
    Yc = H[1, 0] * xx + H[1, 1] * yy + H[1, 2]
    Z = H[2, 0] * xx + H[2, 1] * yy + H[2, 2]
    return (X / Z).astype(np.float32), (Yc / Z).astype(np.float32)


def remap(img: np.ndarray, mx: np.ndarray, my: np.ndarray) -> np.ndarray:
    return cv2.remap(img, mx, my, cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT, borderValue=np.nan)


def fb_error(F_tk: np.ndarray, F_kt: np.ndarray) -> np.ndarray:
    h, w = F_tk.shape[:2]
    xx, yy = grid(h, w)
    back = cv2.remap(F_kt, xx + F_tk[..., 0], yy + F_tk[..., 1], cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT,
                     borderValue=np.nan)
    return np.linalg.norm(F_tk + back, axis=-1)


# ---------------------------------------------------------------- noise


EDGES = np.linspace(-12, 1, 27)


def noise_curve(pairs_dY, pairs_Y) -> np.ndarray | None:
    """Per brightness bin (log2 Y of frame t): the robust spread (1.4826 x median |d|) of the smoothed change between
    frame t and a neighbour where nothing moved (both motions agree, forward-backward reliable)."""
    d = np.concatenate(pairs_dY)
    y = np.concatenate(pairs_Y)
    if d.size < 2000:
        return None
    bins = np.clip(np.digitize(np.log2(np.maximum(y, 1e-6)), EDGES), 0, len(EDGES))
    sig = np.full(len(EDGES) + 1, np.nan)
    for k in range(len(sig)):
        v = d[bins == k]
        if v.size >= 200:
            sig[k] = 1.4826 * np.median(np.abs(v))
    ok = np.isfinite(sig)
    if not ok.any():
        return None
    sig = np.interp(np.arange(len(sig)), np.nonzero(ok)[0], sig[ok])
    return np.maximum(sig, 1e-6)


def sigma_at(curve: np.ndarray, Yt: np.ndarray) -> np.ndarray:
    bins = np.clip(np.digitize(np.log2(np.maximum(Yt, 1e-6)), EDGES), 0, len(EDGES))
    return curve[bins].astype(np.float32)


# ---------------------------------------------------------------- the per-shot analysis


class Shot:
    """Frames of one shot (8-bit codes at 960 wide), analysed at half size."""

    def __init__(self, codes: list[np.ndarray]):
        self.codes = codes
        self.n = len(codes)
        self.lin = [b.lin_of(c) for c in codes]
        self.Yh = [half(l @ Y).astype(np.float32) for l in self.lin]
        self.g = [luma8(c) for c in codes]
        self.prep = [b._prep(l) for l in self.lin]
        self.h, self.w = self.Yh[0].shape
        self.mot = {}
        self.curve = None

    def neighbours(self, t: int):
        r = SET["radius"]
        return [k for k in range(max(0, t - r), min(self.n, t + r + 1)) if k != t]

    def motion(self, t: int, k: int) -> dict:
        if (t, k) in self.mot:
            return self.mot[(t, k)]
        He, cc = h_ecc_half(self.prep[t], self.prep[k])
        Hf, inl = h_feat(self.g[t], self.g[k])
        F = dis(self.g[t], self.g[k])
        Fb = dis(self.g[k], self.g[t])
        m = {"H_ecc": He, "ecc": cc, "H_feat": Hf, "inl": inl, "F": F, "fb": fb_error(F, Fb)}
        self.mot[(t, k)] = m
        return m

    def warps(self, t: int, k: int) -> dict:
        """Neighbour k's half-size luminance brought onto t by each estimator (NaN where it falls outside)."""
        m, h, w = self.motion(t, k), self.h, self.w
        xx, yy = grid(h, w)
        out = {}
        for name in ("H_ecc", "H_feat"):
            out[name] = None if m[name] is None else h_map(m[name], h, w)
        F = m["F"]
        out["F_dis"] = (xx + F[..., 0], yy + F[..., 1])
        return out

    def smooth(self, a: np.ndarray) -> np.ndarray:
        bad = ~np.isfinite(a)
        a = cv2.GaussianBlur(np.where(bad, 0, a).astype(np.float32), (0, 0), SET["smooth_px"])
        return np.where(bad, np.nan, a)

    def calibrate(self, frames=None):
        """The shot's noise curve from nearest neighbours where nothing moved."""
        ds, ys = [], []
        for t in (frames or range(0, self.n, max(1, self.n // 12))):
            for k in (t - 1, t + 1):
                if not 0 <= k < self.n:
                    continue
                m, wp = self.motion(t, k), self.warps(t, k)
                if wp["H_feat"] is None:
                    continue
                xx, yy = grid(self.h, self.w)
                hf = np.stack([wp["H_feat"][0] - xx, wp["H_feat"][1] - yy], -1)
                agree = (np.linalg.norm(m["F"] - hf, axis=-1) < 0.25) & (m["fb"] < 0.5)
                d = self.smooth(remap(self.Yh[k], *wp["H_feat"]) - self.Yh[t])
                ok = agree & np.isfinite(d)
                ds.append(d[ok][::3])
                ys.append(self.Yh[t][ok][::3])
        self.curve = noise_curve(ds, ys) if ds else None
        return self.curve

    def classify(self, t: int) -> dict:
        """Per-pixel counts of the four classes over t's neighbours, and the hybrid/estimator residuals."""
        h, w = self.h, self.w
        xx, yy = grid(h, w)
        sig = sigma_at(self.curve, self.Yh[t]) if self.curve is not None else np.full((h, w), 1e-3, np.float32)
        if SET["align_px"] > 0:   # a sub-pixel misalignment moves an edge: allow it
            ys = self.smooth(self.Yh[t])
            gx, gy = cv2.Sobel(ys, cv2.CV_32F, 1, 0, ksize=3) / 8, cv2.Sobel(ys, cv2.CV_32F, 0, 1, ksize=3) / 8
            sig = np.sqrt(sig ** 2 + (SET["align_px"] * np.sqrt(gx ** 2 + gy ** 2)) ** 2).astype(np.float32)
        cnt = {c: np.zeros((h, w), np.float32) for c in ("static", "scene", "invalid", "two")}
        unexplained = {e: [] for e in ESTIMATORS}
        for k in self.neighbours(t):
            m, wp = self.motion(t, k), self.warps(t, k)
            bgw = wp["H_feat"] or wp["H_ecc"]
            if bgw is None:
                cnt["invalid"] += 1
                continue
            dH = self.smooth(remap(self.Yh[k], *bgw) - self.Yh[t])
            dF = self.smooth(remap(self.Yh[k], *wp["F_dis"]) - self.Yh[t])
            zH, zF = np.abs(dH) / sig, np.abs(dF) / sig
            bg = np.stack([bgw[0] - xx, bgw[1] - yy], -1)
            moves = np.linalg.norm(m["F"] - bg, axis=-1) > SET["motion_min_px"]
            fb_ok = m["fb"] < SET["fb_max_px"]
            inside = np.isfinite(dH)
            tau = SET["tau"]
            static = inside & (zH <= tau)
            invalid = (~inside) | (~static & ~fb_ok)
            one_layer = ~static & ~invalid & (zF <= tau)          # one reliable motion explains the change
            scene = one_layer & moves
            static = static | (one_layer & ~moves)                # a sub-pixel refinement of the background's motion
            two = ~static & ~invalid & ~scene
            for c, v in (("static", static), ("scene", scene), ("invalid", invalid), ("two", two)):
                cnt[c] += v
            for e in ("H_ecc", "H_feat", "F_dis"):
                if wp[e] is None:
                    unexplained[e].append(np.ones((h, w), bool))
                    continue
                d = self.smooth(remap(self.Yh[k], *wp[e]) - self.Yh[t])
                ok = np.isfinite(d) & ((e != "F_dis") | fb_ok)
                unexplained[e].append(~ok | (np.abs(d) / sig > tau))
            unexplained["hybrid"].append(~(static | scene))
        return {"counts": cnt, "n": len(self.neighbours(t)),
                "unexplained": {e: np.mean(v, 0) for e, v in unexplained.items() if v}}

    def confidence(self, t: int, full_hw: tuple[int, int]) -> tuple[np.ndarray, dict]:
        r = self.classify(t)
        for key in [key for key in self.mot if key[0] <= t]:   # frame t's pairs are done with: free them
            del self.mot[key]
        n = max(r["n"], 1)
        c = r["counts"]
        two = c["two"] / n
        prot = (c["scene"] + c["invalid"]) / n
        C = np.clip((two - SET["two_lo"]) / (SET["two_hi"] - SET["two_lo"]), 0, 1) * \
            np.clip(1 - prot / SET["protect_max"], 0, 1)
        C = cv2.GaussianBlur(C.astype(np.float32), (0, 0), SET["c_blur_px"])
        Cf = cv2.resize(C, (full_hw[1], full_hw[0]), interpolation=cv2.INTER_LINEAR)
        return np.clip(Cf, 0, 1), r


# ---------------------------------------------------------------- Step 26b's S on the same frames


def s26b(codes: list[np.ndarray], win: dict, force: bool = False) -> list[np.ndarray]:
    """Step 26b's S for every frame, with its own functions and settings. force (dev only, as 26c's harness 'b26_f'):
    the shot check is bypassed, so the estimator itself can be measured on shots 26b would have left alone."""
    lin = {i: b.lin_of(c) for i, c in enumerate(codes)}
    cache = b.all_pairs({i: b._prep(l) for i, l in lin.items()}, b.SET["radius"], {})
    on, _ = b.shot_is_on(cache)
    on = on or force
    H, W = codes[0].shape[:2]
    sp, n, r = b.Split(W, H, win), len(codes), b.SET["radius"]
    cmap = dict(enumerate(codes))
    return [sp.S(lin, cmap, t, cache, range(max(0, t - r), min(n, t + r + 1))) if on else np.zeros_like(lin[t])
            for t in range(n)], on


def lum(x):
    return np.maximum(x @ Y, 1e-6)


# ---------------------------------------------------------------- composites (Step 24 val split: dev only)


def comp_item(rid: str) -> dict:
    gc.MAPS[:] = MAPS
    out = OUT / "items" / f"comp_{rid}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    rec = {json.loads(l)["id"]: json.loads(l) for l in
           open(MNT + "/rudra_reflection_composites_1_5/recipes.jsonl", encoding="utf-8")}[rid]
    if rec["split"] not in ("val", "train"):
        raise SystemExit("development splits only")
    L = gc.layers(rec)
    codes = [gc.to_sdr(L["base"][i] + L["spec"][i]) for i in range(L["base"].shape[0])]
    H, W = L["matte"].shape
    win = b.window_of(rec, W, H)
    sh = Shot(codes)
    sh.calibrate(list(range(sh.n)))
    S_list, on = s26b(codes, win)
    baseYh = [half(bb @ Y).astype(np.float32) for bb in L["base"]]
    wm = b.window_mask(win, W, H)
    pane = half(L["matte"]) > 0.5
    res = {"id": rid, "pane": bool(rec["pane"]), "on": bool(on), "set": SET, "set_sha": SET_SHA, "frames": sh.n,
           "base_align": {e: {"pane": [], "outside": []} for e in ESTIMATORS}}
    e_m, e_b, e_g, chg_b, chg_g, auc_rows, cstats = [], [], [], [], [], [], []
    for t in range(sh.n):
        # (1) motion: how well each estimator brings the TRUE base of k onto the true base of t
        xx, yy = grid(sh.h, sh.w)
        for k in sh.neighbours(t):
            wp = sh.warps(t, k)
            m = sh.motion(t, k)
            hyb = None
            if wp["H_feat"] is not None:
                use_f = (m["fb"] < SET["fb_max_px"])
                hyb = (np.where(use_f, wp["F_dis"][0], wp["H_feat"][0]), np.where(use_f, wp["F_dis"][1], wp["H_feat"][1]))
            for e, mp in (("H_ecc", wp["H_ecc"]), ("H_feat", wp["H_feat"]), ("F_dis", wp["F_dis"]), ("hybrid", hyb)):
                if mp is None:
                    continue
                d = np.abs(np.log2(np.maximum(remap(baseYh[k], *mp), 1e-6)) - np.log2(np.maximum(baseYh[t], 1e-6)))
                ok = np.isfinite(d)
                for region, msk in (("pane", pane), ("outside", ~pane)):
                    sel = ok & msk
                    if sel.sum() > 100:
                        res["base_align"][e][region].append(float(d[sel].mean()))
        # (2) confidence against the truth, (3) 26b's S kept where C says so
        C, r = sh.confidence(t, (H, W))
        S = S_list[t]
        m_lin, truth = b.lin_of(codes[t]), L["base"][t]
        if rec["pane"]:
            vis = (L["matte"] > 0.5) & (L["spec"][t].max(-1) > 0.02 * np.maximum(truth.max(-1), 1e-3))
            if vis.any():
                yt = np.log2(lum(truth)[vis])
                e_m.append(float(np.abs(np.log2(lum(m_lin)[vis]) - yt).mean()))
                e_b.append(float(np.abs(np.log2(lum(m_lin - S)[vis]) - yt).mean()))
                e_g.append(float(np.abs(np.log2(lum(m_lin - S * C[..., None])[vis]) - yt).mean()))
                cstats.append({"vis_C_mean": float(C[vis].mean()), "vis_C_over_0.5": float((C[vis] > 0.5).mean()),
                               "out_C_over_0.5": float((C[(L["matte"] < 0.05)] > 0.5).mean())})
        else:
            inside = wm > 0.99
            chg_b.append(float(np.abs(np.log2(lum(m_lin - S)[inside]) - np.log2(lum(m_lin)[inside])).mean()))
            chg_g.append(float(np.abs(np.log2(lum(m_lin - S * C[..., None])[inside]) - np.log2(lum(m_lin)[inside])).mean()))
            cstats.append({"win_C_over_0.5": float((C[inside] > 0.5).mean())})
    for e in ESTIMATORS:
        for region in ("pane", "outside"):
            v = res["base_align"][e][region]
            res["base_align"][e][region] = float(np.mean(v)) if v else None
    if e_m:
        res.update(err_master=float(np.mean(e_m)), err_26b=float(np.mean(e_b)), err_gated=float(np.mean(e_g)))
    if chg_b:
        res.update(change_26b=float(np.mean(chg_b)), change_gated=float(np.mean(chg_g)))
    res["C"] = {k: float(np.mean([c[k] for c in cstats])) for k in (cstats[0] if cstats else {})}
    res["noise_curve_ok"] = sh.curve is not None
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def cmd_comp(a) -> int:
    gc.MAPS[:] = MAPS
    ids = a.items or [json.loads(l)["id"] for l in open(MNT + "/rudra_reflection_composites_1_5/recipes.jsonl",
                                                         encoding="utf-8") if json.loads(l)["split"] == a.split]
    t0 = time.time()
    todo = [i for i in ids if not (OUT / "items" / f"comp_{i}.json").exists()]
    with ProcessPoolExecutor(max(1, a.workers)) as ex:
        for k, r in enumerate(ex.map(comp_item, todo), 1):
            print(f"  {r['id']}: pane {r['pane']} C {r['C']} ({time.time() - t0:.0f} s)", flush=True)
            if a.budget and time.time() - t0 > a.budget:
                print("  budget reached: run again", flush=True)
                return 3
    return 0


# ---------------------------------------------------------------- real footage, and real plates with a synthetic reflection


def hybrid_reflection(codes: list[np.ndarray], refl_hdr: np.ndarray, seed: int) -> tuple[list[np.ndarray], dict]:
    """A reflection added to a REAL plate (dev only), the way Step 24's composites add it: a pane (soft quadrilateral
    inside the centred window), Fresnel-like r(x), tint, blur, exposure, a drift of the reflected scene. The plate's own
    light (as the app reads its codes) is the known Base. Returns (spec per frame, recipe)."""
    g = np.random.default_rng(seed)
    H, W = codes[0].shape[:2]
    win = b.CENTRE
    cx, cy, w, h = win["cx"] * W, win["cy"] * H, win["w"] * W * 0.95, win["h"] * H * 0.95
    quad = [[cx - w / 2, cy - h / 2], [cx + w / 2, cy - h / 2], [cx + w / 2, cy + h / 2], [cx - w / 2, cy + h / 2]]
    theta = g.uniform(0, 2 * np.pi)
    pane = {"quad": quad, "feather_px": float(g.uniform(0.01, 0.03) * H), "fresnel_dir": [float(np.cos(theta)), float(np.sin(theta))],
            "r0": 0.04, "r1": 0.25, "tint": [float(1 + g.uniform(-0.05, 0.05)) for _ in range(3)],
            "blur_px": float(g.uniform(0.0, 4.0)), "exposure_ev": float(g.uniform(-1.0, 2.0)),
            "drift_px": [float(g.uniform(-4, 4)), float(g.uniform(-2, 2))]}
    old = (gc.WIDTH, gc.HEIGHT)
    gc.WIDTH, gc.HEIGHT = W, H
    matte, r = gc.pane_maps(pane)
    gc.WIDTH, gc.HEIGHT = old
    gain = (matte * r)[..., None] * np.asarray(pane["tint"], np.float32) * np.float32(2.0 ** pane["exposure_ev"])
    src = cv2.resize(refl_hdr, (W + 400, H + 200), interpolation=cv2.INTER_AREA)
    spec = []
    for i in range(len(codes)):
        M = np.float32([[1, 0, -200 + pane["drift_px"][0] * i], [0, 1, -100 + pane["drift_px"][1] * i]])
        f = cv2.warpAffine(src, M, (W, H), flags=cv2.INTER_LINEAR, borderMode=cv2.BORDER_REFLECT)
        if pane["blur_px"] > 0.05:
            f = cv2.GaussianBlur(f, (0, 0), pane["blur_px"])
        spec.append((f * gain).astype(np.float32))
    return spec, {"pane": pane, "matte": matte}


def real_item(job) -> dict:
    movie, hyb, refl_path = job
    tag = Path(movie).stem + (f"_hyb{hyb}" if hyb is not None else "")
    out = OUT / "items" / f"real_{tag}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    from step10_flicker import frames as movie_frames
    plate = list(movie_frames(Path(movie), 960))
    H, W = plate[0].shape[:2]
    truth = None
    if hyb is not None:
        import step9_baselines as b9
        im = cv2.imread(refl_path, cv2.IMREAD_UNCHANGED)
        hdr = b9.decode_hdr_u16(im[..., ::-1], b9.storage_for(Path(refl_path).parent)).astype(np.float32)
        spec, info = hybrid_reflection(plate, np.maximum(hdr, 0), 20261211 + hyb)
        truth = [b.lin_of(c) for c in plate]
        codes = [gc.to_sdr(truth[i] + spec[i]) for i in range(len(plate))]
        matte = info["matte"]
    else:
        codes, spec, matte = plate, None, None
    sh = Shot(codes)
    sh.calibrate()
    on_check, _ = b.shot_is_on(b.all_pairs({i: b._prep(b.lin_of(c)) for i, c in enumerate(codes[:1 + b.SET["radius"]])},
                                            b.SET["radius"], {}))
    S_list, on = s26b(codes, b.CENTRE, force=True)        # dev: 26b's estimator measured even where it would be off
    wm = b.window_mask(b.CENTRE, W, H)
    inside = wm > 0.99
    rows = []
    for t in range(0, sh.n, EVERY):          # measured on every EVERY-th frame (26b's S is made for every frame)
        C, r = sh.confidence(t, (H, W))
        m_lin, S = b.lin_of(codes[t]), S_list[t]
        row = {"t": t, "unexplained": {e: float(v[half(inside.astype(np.float32)) > 0.5].mean())
                                       for e, v in r["unexplained"].items()}}
        cnt = r["counts"]
        hin = half(inside.astype(np.float32)) > 0.5
        row["classes"] = {c: float((cnt[c][hin] / max(r["n"], 1)).mean()) for c in cnt}
        if truth is None:
            d26 = np.abs(np.log2(lum(m_lin - S)[inside]) - np.log2(lum(m_lin)[inside]))
            dg = np.abs(np.log2(lum(m_lin - S * C[..., None])[inside]) - np.log2(lum(m_lin)[inside]))
            row.update(change_26b=float(d26.mean()), over01_26b=float((d26 > 0.1).mean()),
                       change_gated=float(dg.mean()), over01_gated=float((dg > 0.1).mean()),
                       C_over_0_5=float((C[inside] > 0.5).mean()))
        else:
            tr = truth[t]
            vis = (matte > 0.5) & (spec[t].max(-1) > 0.02 * np.maximum(tr.max(-1), 1e-3))
            if vis.any():
                yt = np.log2(lum(tr)[vis])
                row.update(err_master=float(np.abs(np.log2(lum(m_lin)[vis]) - yt).mean()),
                           err_26b=float(np.abs(np.log2(lum(m_lin - S)[vis]) - yt).mean()),
                           err_gated=float(np.abs(np.log2(lum(m_lin - S * C[..., None])[vis]) - yt).mean()),
                           vis_C_over_0_5=float((C[vis] > 0.5).mean()))
            # where there is no reflection to speak of inside the pane, the plate must be left alone
            quiet = (matte > 0.5) & ~vis
            if quiet.sum() > 500:
                row["quiet_change_gated"] = float(np.abs(np.log2(lum(m_lin - S * C[..., None])[quiet]) -
                                                         np.log2(lum(m_lin)[quiet])).mean())
                row["quiet_change_26b"] = float(np.abs(np.log2(lum(m_lin - S)[quiet]) - np.log2(lum(m_lin)[quiet])).mean())
        rows.append(row)
        if a_diag is not None and t in a_diag:
            save_diag(tag, t, codes[t], C, r, sh, S)
    keys = [k for k in rows[0] if k not in ("t", "unexplained", "classes")]
    summ = {k: float(np.nanmean([rw.get(k, np.nan) for rw in rows])) for k in
            set().union(*[set(rw) for rw in rows]) - {"t", "unexplained", "classes"}}
    summ["unexplained"] = {e: float(np.mean([rw["unexplained"][e] for rw in rows])) for e in rows[0]["unexplained"]}
    summ["classes"] = {c: float(np.mean([rw["classes"][c] for rw in rows])) for c in rows[0]["classes"]}
    res = {"tag": tag, "movie": Path(movie).name, "hybrid": hyb, "reflection_src": Path(refl_path).name if refl_path else None,
           "on_26b_first_frames": bool(on_check), "s26b_forced_on": True, "frames": sh.n, "measured_every": EVERY, "set": SET, "set_sha": SET_SHA, "noise_curve_ok": sh.curve is not None,
           "summary": summ, "keys": keys}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res, indent=1), encoding="utf-8")
    return res


a_diag = None
EVERY = 1


def save_diag(tag, t, c8, C, r, sh, S):
    """One frame's diagnostic sheet: source, confidence, the four classes, 26b's change and the gated change."""
    d = OUT / "diag"
    d.mkdir(parents=True, exist_ok=True)
    H, W = c8.shape[:2]
    n = max(r["n"], 1)
    up = lambda a: cv2.resize(a.astype(np.float32), (W // 2, H // 2), interpolation=cv2.INTER_LINEAR)  # noqa: E731
    gray = lambda a, lo=0.0, hi=1.0: cv2.cvtColor(np.clip((a - lo) / (hi - lo) * 255, 0, 255).astype(np.uint8),  # noqa: E731
                                                  cv2.COLOR_GRAY2BGR)
    src = cv2.resize(c8[..., ::-1], (W // 2, H // 2), interpolation=cv2.INTER_AREA)
    m_lin = b.lin_of(c8)
    ch26 = np.abs(np.log2(lum(m_lin - S)) - np.log2(lum(m_lin)))
    chg = np.abs(np.log2(lum(m_lin - S * C[..., None])) - np.log2(lum(m_lin)))
    cls = np.zeros((sh.h, sh.w, 3), np.float32)
    cls[..., 2] = r["counts"]["two"] / n          # red: two-layer evidence
    cls[..., 1] = r["counts"]["scene"] / n        # green: scene motion (protected)
    cls[..., 0] = r["counts"]["invalid"] / n      # blue: invalid correspondences (protected)
    tiles = [src, gray(cv2.resize(C, (W // 2, H // 2))), (np.clip(cls, 0, 1) * 255).astype(np.uint8),
             gray(cv2.resize(ch26, (W // 2, H // 2)), 0, 0.3), gray(cv2.resize(chg, (W // 2, H // 2)), 0, 0.3),
             gray(r["counts"]["static"] / n)]
    names = ["source", "confidence C", "classes: R two-layer G scene B invalid", "26b change (0-0.3 stop)",
             "gated change (0-0.3 stop)", "static share"]
    for im, nm in zip(tiles, names):
        cv2.putText(im, nm, (8, 22), cv2.FONT_HERSHEY_SIMPLEX, 0.6, (0, 255, 255), 2, cv2.LINE_AA)
    sheet = np.vstack([np.hstack(tiles[:3]), np.hstack(tiles[3:])])
    cv2.imwrite(str(d / f"{tag}_t{t:03d}.jpg"), sheet, [cv2.IMWRITE_JPEG_QUALITY, 88])


def cmd_real(a) -> int:
    global a_diag, EVERY
    a_diag = set(a.diag)
    EVERY = max(1, a.every)
    refl = sorted(str(p) for p in Path(a.refl_dir).glob("*.png")) if a.refl_dir else []
    jobs = [(a.movie, None, None)] + [(a.movie, k, refl[k % len(refl)]) for k in range(a.hybrid)] if refl or not a.hybrid \
        else [(a.movie, None, None)]
    for j in jobs:
        r = real_item(j)
        print(json.dumps({"tag": r["tag"], **{k: r["summary"][k] for k in r["summary"] if k not in ("unexplained", "classes")},
                          "classes": r["summary"]["classes"], "unexplained": r["summary"]["unexplained"]}), flush=True)
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("comp", "real"))
    ap.add_argument("--split", default="val")
    ap.add_argument("--items", nargs="*", default=[])
    ap.add_argument("--workers", type=int, default=3)
    ap.add_argument("--budget", type=float, default=0.0)
    ap.add_argument("--movie")
    ap.add_argument("--hybrid", type=int, default=0)
    ap.add_argument("--refl-dir", default="")
    ap.add_argument("--diag", type=int, nargs="*", default=[])
    ap.add_argument("--every", type=int, default=4, help="real: measure every n-th frame")
    a = ap.parse_args(argv)
    return {"comp": cmd_comp, "real": cmd_real}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
