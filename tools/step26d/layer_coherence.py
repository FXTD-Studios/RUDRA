#!/usr/bin/env python3
"""Step 26d, Experiment 2: reflection evidence pooled over a region along ONE coherent second motion (research,
development data only; reports/step26d/ARCHITECTURE.md).

Experiment 1 showed that per-pixel evidence cannot win: a weak reflection's frame-to-frame change is grain-sized at one
pixel, and a crowd's or fire's change is unexplained by any single motion, so it looked like a second layer. What a
transparent layer has, and grain, crowds and fire do not, is a coherent picture of its own moving rigidly over a region.

Per frame t (half size, as Experiment 1):
  1. observations   Experiment 1's classes per neighbour; 'scene' and 'invalid' observations are left out
  2. layer image    S_t = Y_t - B_t, B_t the second darkest VALID observation (background motion H_feat), never above Y_t
  3. coherence      per tile (48 px, stride 24): phase correlation of S_t against S_(t+d) and S_(t-d) gives the second
                    layer's shift each way; the tile counts as one coherent moving layer only if
                      - both shifts are at least min_shift_px (a layer still against the background cannot be told
                        from it, and edge misalignment correlates at zero shift),
                      - they are opposite and alike (one constant motion: |s+ + s-| small),
                      - S_t shifted onto S_(t+d) correlates (NCC) above rho_lo, on S with energy above the noise
                    E_tile = ramp(min(NCC+, NCC-), rho_lo, rho_hi)
  4. confidence     C2 = bilinear E over tiles, times (1 - ramp(protected share)) from Experiment 1, at full size
  5. use            (a) Step 26b's S x C2, comparable with Experiment 1; (b) the valid-observation layer S_t (step 2)
                    applied as a luminance ratio x C2

Success measure (fixed before this code ran, RESULTS_EXP1.md): on the real no-glass dev clips at most 1 % of window
pixels with C2 > 0.5 and at most 0.02 stop gated change, with the visible reflection's recall as the score.

    python tools/step26d/layer_coherence.py comp --split val [--workers 4] [--budget s]
    python tools/step26d/layer_coherence.py real --movie PATH [--hybrid N --refl-dir DIR] [--diag 24 48]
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

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import step26d.motion_confidence as mc  # noqa: E402

b, gc, Y = mc.b, mc.gc, mc.Y
OUT = REPO / "reports" / "step26d" / "exp2"
# v1 compared S across frames without lining them up on the background (grain-only test: 37 % C > 0.5).
# v2 lined them up, but OpenCV's phase correlation returns the strongest peak only, which inside a pane is often the
# background-tied residue at zero shift, and a smooth grain field still correlates on the flank of that peak.
# v3 (synthetic tests only, before any dev data): the layer's peak is the strongest LOCAL maximum of the phase-
# correlation surface outside a disk of min_shift_px around zero.
# v4 (synthetic tests only): the two directions' peaks are chosen together, as one constant motion, from each surface's
# five strongest (v3 took each direction's strongest alone and often paired a stray peak).
# v5 (synthetic tests only): inside an accepted tile, evidence is per pixel: where the layer's motion explains S better
# than 'tied to the background' does (gain in noise units, ramp gain_lo..gain_hi); tiles blend with Hann weights.
# v6 (synthetic tests only): the tile is a tenth of the frame width, 24 to 48 px (48 on every dev frame).
# v7 (synthetic tests only): the gain is averaged over gain_blur_frac x tile (it was 2 px: a smooth stretch of a
# layer showed no gain even inside an accepted tile).
# v8 (synthetic tests only): the pair is the consistent one with the best NCC among each surface's 8 strongest peaks
# (v4-v7 ranked by peak height, and small tiles' peaks are weak: the true pair often lost to a random one).
# v9: gain 0-1.0 and NCC 0.2-0.45, picked on the synthetic tests only (negatives stay at 0, the layer's inside mean is
# highest), frozen before any development data was run.
# v10 (after the val composites, dev): the layer's shift over d frames often fell outside the search radius (T/3):
# composites move it 10-40 px a frame against the background. Two gaps, d in gaps (1 and 3 frames), the stronger
# evidence kept; peaks searched up to T/2 - 2. v9's results are kept in exp2/v9/.
# v11 (after a dev probe, val_0003): inside glass, two layers make the dense flow fail its forward-backward check, so
# 14-18 % of observations there are 'invalid'; counting them as protected scaled C to about 0.3 on every pane. With the
# region coherence rejecting non-rigid motion, only 'scene' observations (one reliable motion explains the change: a
# mover) protect. v10's results are kept in exp2/v10/.
SET2 = {"version": 11, "protect_classes": ["scene"], "gaps": [1, 3], "peaks": 8, "gain_blur_frac": 0.125, "gain_lo": 0.0, "gain_hi": 1.0, "tile": 48, "stride": 24, "d_real": 4, "d_comp": 2, "min_shift_px": 2.5,
        "consistency_px": 1.5, "consistency_rel": 0.3, "rho_lo": 0.2, "rho_hi": 0.45, "energy_k": 2.0,
        "protect_max": mc.SET["protect_max"], "every": 4}
SET2_SHA = hashlib.sha256(json.dumps([SET2, mc.SET], sort_keys=True).encode()).hexdigest()[:16]


# ---------------------------------------------------------------- per frame: classes and the valid-observation layer


def analyse(sh: "mc.Shot", t: int) -> dict:
    """Experiment 1's per-neighbour classes, and S_t from the second darkest VALID observation (half size)."""
    h, w = sh.h, sh.w
    xx, yy = mc.grid(h, w)
    sig = mc.sigma_at(sh.curve, sh.Yh[t]) if sh.curve is not None else np.full((h, w), 1e-3, np.float32)
    cnt = {c: np.zeros((h, w), np.float32) for c in ("static", "scene", "invalid", "two")}
    stack = [sh.Yh[t]]
    tau = mc.SET["tau"]
    for k in sh.neighbours(t):
        m, wp = sh.motion(t, k), sh.warps(t, k)
        bgw = wp["H_feat"] or wp["H_ecc"]
        if bgw is None:
            cnt["invalid"] += 1
            continue
        yk = mc.remap(sh.Yh[k], *bgw)
        dH = sh.smooth(yk - sh.Yh[t])
        dF = sh.smooth(mc.remap(sh.Yh[k], *wp["F_dis"]) - sh.Yh[t])
        zH, zF = np.abs(dH) / sig, np.abs(dF) / sig
        bg = np.stack([bgw[0] - xx, bgw[1] - yy], -1)
        moves = np.linalg.norm(m["F"] - bg, axis=-1) > mc.SET["motion_min_px"]
        fb_ok = m["fb"] < mc.SET["fb_max_px"]
        inside = np.isfinite(dH)
        static = inside & (zH <= tau)
        invalid = (~inside) | (~static & ~fb_ok)
        one = ~static & ~invalid & (zF <= tau)
        scene = one & moves
        static = static | (one & ~moves)
        two = ~static & ~invalid & ~scene
        for c, v in (("static", static), ("scene", scene), ("invalid", invalid), ("two", two)):
            cnt[c] += v
        stack.append(np.where(static | two, yk, np.inf).astype(np.float32))   # valid observations only
    st = np.stack(stack)
    srt = np.sort(st, 0)
    valid = np.isfinite(st).sum(0)
    q = np.take_along_axis(srt, np.minimum(1, valid - 1)[None], 0)[0]       # second darkest valid (t included)
    base = np.minimum(np.where(np.isfinite(q), q, sh.Yh[t]), sh.Yh[t])
    for key in [key for key in sh.mot if key[0] <= t]:
        del sh.mot[key]
    return {"counts": cnt, "n": len(sh.neighbours(t)), "S": (sh.Yh[t] - base).astype(np.float32),
            "base": base.astype(np.float32), "sig": sig}


# ---------------------------------------------------------------- coherence of the layer image across time


_HANN = {}


def hann(n):
    if n not in _HANN:
        _HANN[n] = cv2.createHanningWindow((n, n), cv2.CV_64F)
    return _HANN[n]


def off_zero_peaks(a: np.ndarray, o: np.ndarray, k: int = 5) -> list[tuple[np.ndarray, float]]:
    """The k strongest local maxima of the phase-correlation surface outside a disk of min_shift_px around zero, as
    (shift s with o(x + s) ~ a(x), sub-pixel by a 3 x 3 centroid; surface value)."""
    T = a.shape[0]
    wdw = hann(T)
    fa = np.fft.fft2((a - a.mean()) * wdw)
    fo = np.fft.fft2((o - o.mean()) * wdw)
    cp = np.conj(fa) * fo
    r = np.real(np.fft.ifft2(cp / np.maximum(np.abs(cp), 1e-12)))
    r = np.fft.fftshift(r)
    c = T // 2
    yy, xx = np.mgrid[0:T, 0:T]
    far = (yy - c) ** 2 + (xx - c) ** 2 >= SET2["min_shift_px"] ** 2
    inner = (yy > 0) & (yy < T - 1) & (xx > 0) & (xx < T - 1) & (np.hypot(yy - c, xx - c) < T / 2 - 2)
    locmax = r >= cv2.dilate(r.astype(np.float32), np.ones((3, 3), np.uint8)) - 1e-12
    cand = far & inner & locmax
    out = []
    oy, ox = np.mgrid[-1:2, -1:2]
    for i in np.argsort(np.where(cand, r, -np.inf), axis=None)[::-1][:k]:
        py, px = divmod(int(i), T)
        if not cand[py, px]:
            break
        w3 = np.maximum(r[py - 1:py + 2, px - 1:px + 2], 0)
        if w3.sum() <= 0:
            continue
        out.append((np.array([px - c + (w3 * ox).sum() / w3.sum(), py - c + (w3 * oy).sum() / w3.sum()]), float(r[py, px])))
    return out


def paired_shifts(a, o_p, o_m):
    """The pair (s+, s-) among both surfaces' top peaks that is one constant motion (s+ ~ -s-) and best explains the
    tile: the largest min(NCC+, NCC-). Returns (s+, s-, NCC+, NCC-) or None."""
    best = None
    k = SET2["peaks"]
    pm = off_zero_peaks(a, o_m, k)
    ncc_m = {}
    for sp, _ in off_zero_peaks(a, o_p, k):
        n_p = None
        for j, (sm, _) in enumerate(pm):
            mag = 0.5 * (np.linalg.norm(sp) + np.linalg.norm(sm))
            if np.linalg.norm(sp + sm) > max(SET2["consistency_px"], SET2["consistency_rel"] * mag):
                continue
            n_p = ncc_shift(a, o_p, sp) if n_p is None else n_p
            if j not in ncc_m:
                ncc_m[j] = ncc_shift(a, o_m, sm)
            if best is None or min(n_p, ncc_m[j]) > min(best[2], best[3]):
                best = (sp, sm, n_p, ncc_m[j])
    return best


def ncc_shift(a, bb, s):
    """NCC of a against bb moved by s (bb(x + s) ~ a(x)), on their overlap."""
    M = np.float32([[1, 0, -s[0]], [0, 1, -s[1]]])
    bw = cv2.warpAffine(bb, M, (a.shape[1], a.shape[0]), flags=cv2.INTER_LINEAR, borderValue=np.nan)
    ok = np.isfinite(bw)
    if ok.sum() < 0.4 * a.size:
        return 0.0
    x, y = a[ok] - a[ok].mean(), bw[ok] - bw[ok].mean()
    den = np.sqrt((x * x).sum() * (y * y).sum())
    return float((x * y).sum() / den) if den > 0 else 0.0


def coherence(S_t, S_p, S_m, sig_t) -> tuple[np.ndarray, dict]:
    """Per tile: evidence that S_t is one picture moving at a constant shift (seen in S_(t+d) and S_(t-d))."""
    h, w = S_t.shape
    T = int(np.clip(round(w / 10), 24, SET2["tile"]))   # a tenth of the width (48 at 480, the real and composite frames)
    st = T // 2
    ys = list(range(0, max(1, h - T + 1), st))
    xs = list(range(0, max(1, w - T + 1), st))
    E = np.zeros((len(ys), len(xs)), np.float32)
    num = np.zeros((h, w), np.float32)
    den = np.full((h, w), 1e-6, np.float32)
    wt = hann(T).astype(np.float32) + 1e-3
    shifts = []
    for i, y0 in enumerate(ys):
        for j, x0 in enumerate(xs):
            a = S_t[y0:y0 + T, x0:x0 + T]
            den[y0:y0 + T, x0:x0 + T] += wt
            if a.std() < SET2["energy_k"] * float(np.median(sig_t[y0:y0 + T, x0:x0 + T])):
                continue
            op, om = S_p[y0:y0 + T, x0:x0 + T], S_m[y0:y0 + T, x0:x0 + T]
            pair = paired_shifts(a, op, om)
            if pair is None:
                continue
            sp, sm, np_, nm = pair
            mag = 0.5 * (np.linalg.norm(sp) + np.linalg.norm(sm))
            if min(np.linalg.norm(sp), np.linalg.norm(sm)) < SET2["min_shift_px"]:
                continue
            if np.linalg.norm(sp + sm) > max(SET2["consistency_px"], SET2["consistency_rel"] * mag):
                continue
            r = min(np_, nm)
            E[i, j] = np.clip((r - SET2["rho_lo"]) / (SET2["rho_hi"] - SET2["rho_lo"]), 0, 1)
            if E[i, j] > 0:
                shifts.append(float(mag))
                sg = np.maximum(sig_t[y0:y0 + T, x0:x0 + T], 1e-6)
                g = None
                for o_, s_ in ((op, sp), (om, sm)):
                    M = np.float32([[1, 0, -s_[0]], [0, 1, -s_[1]]])
                    osh = cv2.warpAffine(o_, M, (T, T), flags=cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
                    gi = cv2.GaussianBlur((np.abs(a - o_) - np.abs(a - osh)).astype(np.float32), (0, 0),
                                          SET2["gain_blur_frac"] * T) / sg
                    g = gi if g is None else np.minimum(g, gi)
                gp = np.clip((g - SET2["gain_lo"]) / (SET2["gain_hi"] - SET2["gain_lo"]), 0, 1)
                num[y0:y0 + T, x0:x0 + T] += wt * E[i, j] * gp
    Eh = num / den
    return Eh, {"tiles": int(E.size), "tiles_on": int((E > 0).sum()), "median_shift": float(np.median(shifts)) if shifts else None}


def onto_t(sh: "mc.Shot", t: int, u: int, S_u: np.ndarray) -> np.ndarray:
    """S of frame u brought onto frame t by the BACKGROUND's motion (corner homography; ECC if it fails), so anything
    tied to the background (grain bias, misalignment at edges) lands at zero shift and only a layer moving unlike the
    background is left with a shift. Outside the frame: 0."""
    H, _ = mc.h_feat(sh.g[t], sh.g[u])
    if H is None:
        H, _ = mc.h_ecc_half(sh.prep[t], sh.prep[u])
    if H is None:
        return np.zeros_like(S_u)
    out = mc.remap(S_u, *mc.h_map(H, sh.h, sh.w))
    return np.nan_to_num(out, nan=0.0).astype(np.float32)


def confidence2(sh: "mc.Shot", A: dict, t: int, d=None, full_hw=None) -> tuple[np.ndarray, dict]:
    """C2 for frame t from every gap in SET2["gaps"] (or the one gap d) whose frames t-d and t+d were analysed."""
    a_t = A[t]
    Eh, info = None, {"gaps": []}
    for g in ([d] if d is not None else SET2["gaps"]):
        if (t + g) not in A or (t - g) not in A:
            continue
        S_p, S_m = onto_t(sh, t, t + g, A[t + g]["S"]), onto_t(sh, t, t - g, A[t - g]["S"])
        e, inf = coherence(a_t["S"], S_p, S_m, a_t["sig"])
        Eh = e if Eh is None else np.maximum(Eh, e)
        info["gaps"].append(g)
        for k, v in inf.items():
            info[f"{k}_d{g}"] = v
    if Eh is None:
        Eh = np.zeros_like(a_t["S"])
    n = max(a_t["n"], 1)
    prot = sum(a_t["counts"][c] for c in SET2["protect_classes"]) / n
    C = Eh * np.clip(1 - prot / SET2["protect_max"], 0, 1)
    C = cv2.GaussianBlur(C.astype(np.float32), (0, 0), mc.SET["c_blur_px"])
    return np.clip(cv2.resize(C, (full_hw[1], full_hw[0]), interpolation=cv2.INTER_LINEAR), 0, 1), info


def apply_own(m_lin: np.ndarray, a_t: dict, C: np.ndarray, full_hw) -> np.ndarray:
    """The valid-observation layer as a luminance ratio (half-size Base/Y upsampled), weighted by C."""
    ratio = np.clip(a_t["base"] / np.maximum(a_t["base"] + a_t["S"], 1e-6), 0, 1)
    rf = cv2.resize(ratio.astype(np.float32), (full_hw[1], full_hw[0]), interpolation=cv2.INTER_LINEAR)
    return m_lin * (1 - C * (1 - rf))[..., None]


def lum(x):
    return np.maximum(x @ Y, 1e-6)


def frames_analysis(sh, ts):
    return {t: analyse(sh, t) for t in sorted(set(ts))}


# ---------------------------------------------------------------- composites (dev)


def comp_item(rid: str) -> dict:
    gc.MAPS[:] = mc.MAPS
    out = OUT / "items" / f"comp_{rid}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    rec = {json.loads(l)["id"]: json.loads(l) for l in
           open(mc.MNT + "/rudra_reflection_composites_1_5/recipes.jsonl", encoding="utf-8")}[rid]
    if rec["split"] not in ("val", "train"):
        raise SystemExit("development splits only")
    for attempt in range(3):          # the G: bridge sometimes returns a read error: retry the clip
        try:
            L = gc.layers(rec)
            break
        except SystemExit:
            if attempt == 2:
                raise
            time.sleep(2)
    codes = [gc.to_sdr(L["base"][i] + L["spec"][i]) for i in range(L["base"].shape[0])]
    H, W = L["matte"].shape
    win = b.window_of(rec, W, H)
    sh = mc.Shot(codes)
    sh.calibrate(list(range(sh.n)))
    S26, on = mc.s26b(codes, win)
    A = frames_analysis(sh, range(sh.n))
    g0 = min(SET2["gaps"])
    wm = b.window_mask(win, W, H)
    e_m, e_b, e_g, e_o, chg = [], [], [], [], {"26b": [], "g26b": [], "own": []}
    cst = []
    for t in range(g0, sh.n - g0):
        C, info = confidence2(sh, A, t, None, (H, W))
        info = {"tiles_on": sum(v for k, v in info.items() if k.startswith("tiles_on")),
                "tiles": sum(v for k, v in info.items() if k.startswith("tiles_d"))}
        m_lin, truth = b.lin_of(codes[t]), L["base"][t]
        out_g = m_lin - S26[t] * C[..., None]
        out_o = apply_own(m_lin, A[t], C, (H, W))
        if rec["pane"]:
            vis = (L["matte"] > 0.5) & (L["spec"][t].max(-1) > 0.02 * np.maximum(truth.max(-1), 1e-3))
            if vis.any():
                yt = np.log2(lum(truth)[vis])
                e_m.append(float(np.abs(np.log2(lum(m_lin)[vis]) - yt).mean()))
                e_b.append(float(np.abs(np.log2(lum(m_lin - S26[t])[vis]) - yt).mean()))
                e_g.append(float(np.abs(np.log2(lum(out_g)[vis]) - yt).mean()))
                e_o.append(float(np.abs(np.log2(lum(out_o)[vis]) - yt).mean()))
                cst.append({"vis_C_over_0.5": float((C[vis] > 0.5).mean()),
                            "out_C_over_0.5": float((C[L["matte"] < 0.05] > 0.5).mean()), **info})
        else:
            inside = wm > 0.99
            for k, o in (("26b", m_lin - S26[t]), ("g26b", out_g), ("own", out_o)):
                chg[k].append(float(np.abs(np.log2(lum(o)[inside]) - np.log2(lum(m_lin)[inside])).mean()))
            cst.append({"win_C_over_0.5": float((C[inside] > 0.5).mean()), **info})
    res = {"id": rid, "pane": bool(rec["pane"]), "on_26b": bool(on), "set2": SET2, "set2_sha": SET2_SHA,
           "frames_measured": list(range(g0, sh.n - g0))}
    if e_m:
        res.update(err_master=float(np.mean(e_m)), err_26b=float(np.mean(e_b)), err_g26b=float(np.mean(e_g)),
                   err_own=float(np.mean(e_o)))
    if chg["26b"]:
        res.update({f"change_{k}": float(np.mean(v)) for k, v in chg.items()})
    keys = [k for k in (cst[0] if cst else {}) if k != "median_shift"]
    res["C"] = {k: float(np.mean([c[k] for c in cst])) for k in keys}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def cmd_comp(a) -> int:
    gc.MAPS[:] = mc.MAPS
    ids = a.items or [json.loads(l)["id"] for l in open(mc.MNT + "/rudra_reflection_composites_1_5/recipes.jsonl",
                                                         encoding="utf-8") if json.loads(l)["split"] == a.split]
    todo = [i for i in ids if not (OUT / "items" / f"comp_{i}.json").exists()]
    t0 = time.time()
    with ProcessPoolExecutor(max(1, a.workers)) as ex:
        for r in ex.map(comp_item, todo):
            print(f"  {r['id']}: {r.get('C')} ({time.time() - t0:.0f} s)", flush=True)
            if a.budget and time.time() - t0 > a.budget:
                print("  budget reached: run again", flush=True)
                return 3
    return 0


# ---------------------------------------------------------------- real footage and hybrids (dev)


def real_item(movie, hyb, refl_path, diag) -> dict:
    tag = Path(movie).stem + (f"_hyb{hyb}" if hyb is not None else "")
    out = OUT / "items" / f"real_{tag}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    from step10_flicker import frames as movie_frames
    plate = list(movie_frames(Path(movie), 960))
    H, W = plate[0].shape[:2]
    truth = spec = matte = None
    if hyb is not None:
        import step9_baselines as b9
        im = cv2.imread(refl_path, cv2.IMREAD_UNCHANGED)
        hdr = b9.decode_hdr_u16(im[..., ::-1], b9.storage_for(Path(refl_path).parent)).astype(np.float32)
        spec, info = mc.hybrid_reflection(plate, np.maximum(hdr, 0), 20261211 + hyb)   # the same reflection as Exp 1
        truth = [b.lin_of(c) for c in plate]
        codes = [gc.to_sdr(truth[i] + spec[i]) for i in range(len(plate))]
        matte = info["matte"]
        del truth
    else:
        codes = plate
    del plate
    sh = mc.Shot(codes)
    sh.calibrate()
    S26, _ = mc.s26b(codes, b.CENTRE, force=True)
    S26 = {t: S26[t] for t in range(0, sh.n, SET2["every"])}            # only the measured frames are kept
    ev, gmax = SET2["every"], max(SET2["gaps"])
    ts = list(range(0, sh.n, ev))
    A = {}
    rows = []
    inside = b.window_mask(b.CENTRE, W, H) > 0.99
    for t in ts:
        for u in sorted({t} | {t + s * g for g in SET2["gaps"] for s in (-1, 1)}):
            if 0 <= u < sh.n and u not in A:
                A[u] = analyse(sh, u)
        if t - min(SET2["gaps"]) < 0 or t + min(SET2["gaps"]) >= sh.n:
            continue
        C, info = confidence2(sh, A, t, None, (H, W))
        info = {"tiles_on": sum(v for k, v in info.items() if k.startswith("tiles_on")),
                "tiles": sum(v for k, v in info.items() if k.startswith("tiles_d"))}
        m_lin = b.lin_of(codes[t])
        out_g = m_lin - S26[t] * C[..., None]
        out_o = apply_own(m_lin, A[t], C, (H, W))
        row = {"t": t, **{k: v for k, v in info.items() if v is not None}}
        if spec is None:
            for k, o in (("26b", m_lin - S26[t]), ("g26b", out_g), ("own", out_o)):
                dd = np.abs(np.log2(lum(o)[inside]) - np.log2(lum(m_lin)[inside]))
                row[f"change_{k}"], row[f"over01_{k}"] = float(dd.mean()), float((dd > 0.1).mean())
            row["C_over_0_5"] = float((C[inside] > 0.5).mean())
        else:
            tr = b.lin_of(plate_codes_cache(movie)[t])
            vis = (matte > 0.5) & (spec[t].max(-1) > 0.02 * np.maximum(tr.max(-1), 1e-3))
            if vis.any():
                yt = np.log2(lum(tr)[vis])
                for k, o in (("master", m_lin), ("26b", m_lin - S26[t]), ("g26b", out_g), ("own", out_o)):
                    row[f"err_{k}"] = float(np.abs(np.log2(lum(o)[vis]) - yt).mean())
                row["vis_C_over_0_5"] = float((C[vis] > 0.5).mean())
            quiet = (matte > 0.5) & ~vis
            if quiet.sum() > 500:
                for k, o in (("26b", m_lin - S26[t]), ("g26b", out_g), ("own", out_o)):
                    row[f"quiet_change_{k}"] = float(np.abs(np.log2(lum(o)[quiet]) - np.log2(lum(m_lin)[quiet])).mean())
        rows.append(row)
        if t in diag:
            save_diag(tag, t, codes[t], C, A[t], S26[t], out_o)
        for u in [u for u in A if u < t + ev - gmax]:
            A.pop(u)
    keys = set().union(*[set(r) for r in rows]) - {"t"}
    summ = {k: float(np.nanmean([r.get(k, np.nan) for r in rows])) for k in sorted(keys)}
    res = {"tag": tag, "movie": Path(movie).name, "hybrid": hyb, "reflection_src": Path(refl_path).name if refl_path else None,
           "frames": sh.n, "measured": [r["t"] for r in rows], "s26b_forced_on": True, "set2": SET2,
           "set2_sha": SET2_SHA, "summary": summ}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res, indent=1), encoding="utf-8")
    return res


_PLATE = {}


def plate_codes_cache(movie):
    if movie not in _PLATE:
        from step10_flicker import frames as movie_frames
        _PLATE.clear()
        _PLATE[movie] = list(movie_frames(Path(movie), 960))
    return _PLATE[movie]


def save_diag(tag, t, c8, C, a_t, S26, out_o):
    d = OUT / "diag"
    d.mkdir(parents=True, exist_ok=True)
    H, W = c8.shape[:2]
    hw = (W // 2, H // 2)
    gray = lambda a, lo=0.0, hi=1.0: cv2.cvtColor(np.clip((cv2.resize(a.astype(np.float32), hw) - lo) / (hi - lo) * 255,  # noqa: E731
                                                          0, 255).astype(np.uint8), cv2.COLOR_GRAY2BGR)
    m_lin = b.lin_of(c8)
    S = a_t["S"]
    tiles = [cv2.resize(c8[..., ::-1], hw, interpolation=cv2.INTER_AREA), gray(C),
             gray(S / np.maximum(a_t["base"] + S, 1e-6), 0, 0.3),
             gray(np.abs(np.log2(lum(m_lin - S26)) - np.log2(lum(m_lin))), 0, 0.3),
             gray(np.abs(np.log2(lum(out_o)) - np.log2(lum(m_lin))), 0, 0.3),
             gray((a_t["counts"]["scene"] + a_t["counts"]["invalid"]) / max(a_t["n"], 1))]
    names = ["source", "confidence C2 (coherent layer)", "layer S / Y (0-0.3)", "26b change (0-0.3 stop)",
             "26d own change (0-0.3 stop)", "protected share (Exp 1)"]
    for im, nm in zip(tiles, names):
        cv2.putText(im, nm, (8, 22), cv2.FONT_HERSHEY_SIMPLEX, 0.6, (0, 255, 255), 2, cv2.LINE_AA)
    cv2.imwrite(str(d / f"{tag}_t{t:03d}.jpg"), np.vstack([np.hstack(tiles[:3]), np.hstack(tiles[3:])]),
                [cv2.IMWRITE_JPEG_QUALITY, 88])


def cmd_real(a) -> int:
    refl = sorted(str(p) for p in Path(a.refl_dir).glob("*.png")) if a.refl_dir else []
    jobs = [(a.movie, None, None)] + [(a.movie, k, refl[k % len(refl)]) for k in range(a.hybrid) if refl]
    for j in jobs:
        r = real_item(*j, set(a.diag))
        print(json.dumps({"tag": r["tag"], **r["summary"]}), flush=True)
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
    a = ap.parse_args(argv)
    return {"comp": cmd_comp, "real": cmd_real}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
