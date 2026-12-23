#!/usr/bin/env python3
"""Step 26d, Experiment 2c: two-layer separation along two motions (research, development data only;
reports/step26d/RESULTS_EXP2C.md, whose section 0 registered the success measure before this file was written).

Why (exp2c/loss_count): Experiment 2's layer S_t = Y_t - (second darkest aligned neighbour) holds about a tenth of a
strong reflection (S/Y 5 % where the reflection is 51 % of the light): a smooth reflection drifting a few pixels a
frame hardly changes along its path, so the minimum keeps most of it as background. And its per-pixel gain and
protection then drop most of what is left (30 % -> 3 % of the pixels).

2c, per frame t (half size, luminance):
  1. background motion    Experiment 2's corner homography (ECC if it fails): J_k = Y_k brought onto t
  2. reflection motion    one translation v per frame against the background, from Experiment 2's tile test (both
                          gaps): the mode of (s+ - s-) / 2g over accepted tiles (the candidate most tile weight agrees
                          with within v_inlier_px). Established only if at least v_min_tiles tiles have E >= 0.5 and
                          the mode's support is at least v_min_support and v_inlier_share of all tile weight;
                          otherwise nothing is changed in this frame
  3. layers               alternating robust minima (Szeliski, Avidan & Anandan 2000), coarse to fine, in t's coordinates:
                            B = min2_k [ J_k - R(x - (k-t) v) ]        R = max(0, min2_k [ (J_k - B)(x + (k-t) v) ])
                          from R = 0, iters times; min2 = second smallest valid value (robust to one outlier)
  4. weight               where two layers explain the frames better than one: G = (E1 - E2) / sigma, E1 the median
                          |J_k - median_k J_k| and E2 the median |J_k - B - R(x - (k-t) v)|; W = ramp(G, g_lo, g_hi),
                          spread over a region (Gaussian w_sigma, x w_gain, clipped) so a smooth stretch of a
                          reflection next to its textured parts is kept; and only where R exceeds r_k x sigma
  5. output               the master's light scaled by 1 - W (1 - B / Y), upsampled (as Experiment 2's apply_own)

    python tools/step26d/layers_2c.py comp --ver v1 [--workers 4 --per-call 8]
    python tools/step26d/layers_2c.py real --movie tmp/step26d/dev/FoodMarket.mkv --ver v1 [--hybrid 0 --refl PNG]
    python tools/step26d/layers_2c.py summary --ver v1
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
import time
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import step26d.layer_coherence as lc  # noqa: E402
import step26d.motion_confidence as mc  # noqa: E402
import step26d.registration_2b as r2  # noqa: E402

b, gc = mc.b, mc.gc
OUT = REPO / "reports" / "step26d" / "exp2c"

# Every version, with the reason for each change (RESULTS_EXP2C.md repeats them).
VERSIONS = {
    # v1, settled on the synthetic tests only, before any dev data. One change during them: the reflection's motion
    # is the mode of the tiles' motions (support >= 3, share >= 0.25), not their weighted median (share >= 0.5),
    # which a gap's random tiles pulled off the true motion. And a second: the layers are solved coarse to fine
    # (min_level_px), after the true-motion probe showed full-size alternation recovering a sixth of the reflection.
    # Then: the motion pools the tiles of the frames within pool_frames, its share measured within the gap carrying
    # most of the support; and the weight's spread, probed at (sigma, gain) (8, 2) (16, 3) (16, 6) (24, 6): layer
    # ratio 0.57 / 0.49 / 0.49 / 0.34, the opaque mover's W > 0.5 2.8 / 0.36 / 8.7 / 0.49 %. (16, 3) is frozen: the
    # mover jumped to 8.7 % right next to (24, 6), so its 0.34 is not trusted to hold.
    "v1": {"iters": 15, "v_min_tiles": 3, "v_inlier_px": 0.5, "v_min_support": 3.0, "v_inlier_share": 0.25,
           "g_lo": 1.0, "g_hi": 3.0, "w_sigma": 16.0, "w_gain": 3.0, "r_k": 1.0, "min_level_px": 40, "pool_frames": 8},
    # v2 (after v1's scored composite run failed G1: motion established in 4 % of pane frames): v1's vote was won
    # by an artefact. Hundreds of tiles per frame pass Experiment 2's tile test outside any glass (its per-pixel
    # gain was what silenced them), their shifts piled at about 3 px along the axes, and the share fell to 0.05. In
    # v2 a tile's vote is its E times its mean per-pixel gain. Nothing else changes.
}
VERSIONS["v2"] = {**VERSIONS["v1"], "vote_gain": True}


def set_sha(ver):
    return hashlib.sha256(json.dumps([VERSIONS[ver], lc.SET2, mc.SET], sort_keys=True).encode()).hexdigest()[:16]


# ---------------------------------------------------------------- 2. the reflection's motion


def tile_motions(S_t, S_p, S_m, sig_t, g, vote_gain=False):
    """Experiment 2's tile test (its own functions and settings); per accepted tile: (v per frame, E, gap)."""
    S2 = lc.SET2
    h, w = S_t.shape
    T = int(np.clip(round(w / 10), 24, S2["tile"]))
    out = []
    for y0 in range(0, max(1, h - T + 1), T // 2):
        for x0 in range(0, max(1, w - T + 1), T // 2):
            sl = (slice(y0, y0 + T), slice(x0, x0 + T))
            a = S_t[sl]
            if a.std() < S2["energy_k"] * float(np.median(sig_t[sl])):
                continue
            pair = lc.paired_shifts(a, S_p[sl], S_m[sl])
            if pair is None:
                continue
            sp, sm, np_, nm = pair
            mag = 0.5 * (np.linalg.norm(sp) + np.linalg.norm(sm))
            if min(np.linalg.norm(sp), np.linalg.norm(sm)) < S2["min_shift_px"] or \
                    np.linalg.norm(sp + sm) > max(S2["consistency_px"], S2["consistency_rel"] * mag):
                continue
            E = float(np.clip((min(np_, nm) - S2["rho_lo"]) / (S2["rho_hi"] - S2["rho_lo"]), 0, 1))
            if E > 0 and vote_gain:
                # v2: the tile votes only as far as the layer's motion explains it better than the background does
                # (Experiment 2's per-pixel gain, averaged over the tile); used for the vote, not for the output.
                sg = np.maximum(sig_t[sl], 1e-6)
                g_ = None
                for o_, s_ in ((S_p[sl], sp), (S_m[sl], sm)):
                    M = np.float32([[1, 0, -s_[0]], [0, 1, -s_[1]]])
                    osh = cv2.warpAffine(o_, M, (T, T), flags=cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
                    gi = cv2.GaussianBlur((np.abs(a - o_) - np.abs(a - osh)).astype(np.float32), (0, 0),
                                          S2["gain_blur_frac"] * T) / sg
                    g_ = gi if g_ is None else np.minimum(g_, gi)
                E *= float(np.clip((g_ - S2["gain_lo"]) / (S2["gain_hi"] - S2["gain_lo"]), 0, 1).mean())
            if E > 0:
                out.append(((sp - sm) / (2.0 * g), E, g))
    return out


def tiles_at(sh, A, t, ver="v1"):
    """Frame t's accepted tiles, both gaps: [(v per frame, weight, gap)]."""
    tiles = []
    for g in lc.SET2["gaps"]:
        if (t + g) in A and (t - g) in A:
            tiles += tile_motions(A[t]["S"], lc.onto_t(sh, t, t + g, A[t + g]["S"]),
                                  lc.onto_t(sh, t, t - g, A[t - g]["S"]), A[t]["sig"], g,
                                  VERSIONS[ver].get("vote_gain", False))
    return tiles


def reflection_motion(tiles, s):
    """v (half-size px per frame, the reflection against the background) or None, from tiles pooled over the frames
    within pool_frames of t, and what decided it."""
    info = {"tiles": len(tiles), "strong": int(sum(E >= 0.5 for _, E, _ in tiles))}
    if info["strong"] < s["v_min_tiles"]:
        return None, info
    V = np.array([v for v, _, _ in tiles])
    W = np.array([E for _, E, _ in tiles])
    Gp = np.array([g for _, _, g in tiles])
    # The mode, not the median: each tile's motion is a candidate; the one most tile weight agrees with wins, and v is
    # its inliers' weighted mean (synthetic tests: gap 1's accepted tiles are random where the true shift is under
    # min_shift_px, and pulled a median off the gap-3 cluster).
    agree = np.linalg.norm(V[:, None] - V[None], axis=-1) <= s["v_inlier_px"]
    sup = (agree * W[None]).sum(1)
    inl = agree[int(np.argmax(sup))]
    v = (V[inl] * W[inl, None]).sum(0) / W[inl].sum()
    near = np.linalg.norm(V - v, axis=1) <= s["v_inlier_px"]
    support = float(W[near].sum())
    # The share within the gap that carries most of the support: a gap whose true shift is under min_shift_px
    # contributes only random tiles, which would otherwise dilute the share (synthetic tests).
    gb = max(set(Gp.tolist()), key=lambda g: W[near & (Gp == g)].sum())
    share = float(W[near & (Gp == gb)].sum() / W[Gp == gb].sum())
    info.update(v=v.tolist(), support=support, inlier_share=share, gap=int(gb))
    return (v if support >= s["v_min_support"] and share >= s["v_inlier_share"] else None), info


# ---------------------------------------------------------------- 3-4. the layers and the weight


def shift(img, d):
    """img moved by d: out(x) = img(x - d); NaN where it falls outside."""
    M = np.float32([[1, 0, d[0]], [0, 1, d[1]]])
    return cv2.warpAffine(img.astype(np.float32), M, (img.shape[1], img.shape[0]), flags=cv2.INTER_LINEAR,
                          borderMode=cv2.BORDER_CONSTANT, borderValue=np.nan)


def min2(st):
    """Second smallest finite value along axis 0 (the smallest when fewer than 3 are finite); NaN if none."""
    a = np.where(np.isfinite(st), st, np.inf)
    srt = np.sort(a, 0)
    nv = np.isfinite(st).sum(0)
    out = np.where(nv >= 3, srt[1], srt[0])
    return np.where(nv > 0, out, np.nan)


def separate(J, dk, v, s):
    """Alternating robust minima, coarse to fine. J: (K, h, w) aligned on the background (NaN outside), dk: frame
    offsets k - t. A reflection's smooth part is pinned only where a chain of its motions reaches light with no
    reflection, one motion path per iteration: at full size that takes many iterations (synthetic: 40 iterations
    recovered R/Y 0.06 of a true 0.28), so the levels run from the coarsest at least min_level_px wide (3 levels on
    160 px, 4 on 480) to full size, each started from the coarser R."""
    h, w = J.shape[1:]
    levels = int(np.floor(np.log2(max(w, 1) / s["min_level_px"]))) + 1 if w >= s["min_level_px"] else 1
    i0 = list(dk).index(0)
    R = None
    for lev in range(levels - 1, -1, -1):
        f = 2 ** lev
        size = (max(1, w // f), max(1, h // f))
        Jl = J if f == 1 else np.stack([cv2.resize(j, size, interpolation=cv2.INTER_AREA) for j in J])
        Jt = Jl[i0]
        R = np.zeros(Jl.shape[1:], np.float32) if R is None else \
            cv2.resize(R, (Jl.shape[2], Jl.shape[1]), interpolation=cv2.INTER_LINEAR)
        for _ in range(s["iters"]):
            B = min2(np.stack([Jl[i] - np.nan_to_num(shift(R, d * v / f), nan=0.0) for i, d in enumerate(dk)]))
            B = np.clip(np.where(np.isfinite(B), B, Jt), 0, Jt)
            R = min2(np.stack([shift(Jl[i] - B, -d * v / f) for i, d in enumerate(dk)]))
            R = np.clip(np.nan_to_num(R, nan=0.0), 0, None).astype(np.float32)
    return B.astype(np.float32), R


def weight(J, dk, v, B, R, sig, s):
    pred = np.stack([B + np.nan_to_num(shift(R, d * v), nan=0.0) for d in dk])
    E2 = np.nanmedian(np.abs(J - pred), 0)
    E1 = np.nanmedian(np.abs(J - np.nanmedian(J, 0)), 0)
    G = np.nan_to_num((E1 - E2) / np.maximum(sig, 1e-6), nan=0.0)
    w = np.clip((G - s["g_lo"]) / (s["g_hi"] - s["g_lo"]), 0, 1).astype(np.float32)
    w = np.clip(s["w_gain"] * cv2.GaussianBlur(w, (0, 0), s["w_sigma"]), 0, 1)
    w *= (R > s["r_k"] * sig)
    return cv2.GaussianBlur(w.astype(np.float32), (0, 0), mc.SET["c_blur_px"]), G


def bg_homography(sh, t, k):
    """The background map Experiment 2 uses (corner homography, ECC if it fails), without the dense flows."""
    Hm, _ = mc.h_feat(sh.g[t], sh.g[k])
    if Hm is None:
        Hm, _ = mc.h_ecc_half(sh.prep[t], sh.prep[k])
    return None if Hm is None else mc.h_map(Hm, sh.h, sh.w)


def frame_2c(sh, A, t, ver, full_hw, pool):
    """(output light at full size as a function of the master, W full size, info) for frame t. pool: {frame: tiles}
    of the frames analysed so far and ahead; those within pool_frames of t vote on the reflection's motion."""
    s = VERSIONS[ver]
    v, info = reflection_motion([x for u, tl in pool.items() if abs(u - t) <= s["pool_frames"] for x in tl], s)
    H, W_ = full_hw
    if v is None:
        return None, np.zeros(full_hw, np.float32), info
    dk, J = [0], [sh.Yh[t]]
    for k in sh.neighbours(t):
        bgw = bg_homography(sh, t, k)
        if bgw is None:
            continue
        dk.append(k - t)
        J.append(mc.remap(sh.Yh[k], *bgw))
    J = np.stack(J).astype(np.float32)
    dk = np.array(dk, np.float32)
    B, R = separate(J, dk, v, s)
    w, G = weight(J, dk, v, B, R, A[t]["sig"], s)
    ratio = np.clip(B / np.maximum(sh.Yh[t], 1e-6), 0, 1)
    rf = cv2.resize(ratio.astype(np.float32), (W_, H), interpolation=cv2.INTER_LINEAR)
    wf = np.clip(cv2.resize(w, (W_, H), interpolation=cv2.INTER_LINEAR), 0, 1)
    info["R_over_Y_median"] = float(np.median((R / np.maximum(sh.Yh[t], 1e-6))[w > 0.5])) if (w > 0.5).any() else None
    return (lambda m_lin: m_lin * (1 - wf * (1 - rf))[..., None]), wf, info


# ---------------------------------------------------------------- composites (dev)


def comp_item(rid, ver):
    gc.MAPS[:] = mc.MAPS
    out = OUT / ver / "items" / f"comp_{rid}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    rec = {json.loads(l)["id"]: json.loads(l) for l in
           open(mc.MNT + "/rudra_reflection_composites_1_5/recipes.jsonl", encoding="utf-8")}[rid]
    if rec["split"] not in ("val", "train"):
        raise SystemExit("development splits only")
    L = gc.layers(rec)
    codes = [gc.to_sdr(L["base"][i] + L["spec"][i]) for i in range(L["base"].shape[0])]
    H, W = L["matte"].shape
    sh = mc.Shot(codes)
    sh.calibrate(list(range(sh.n)))
    A = {t: lc.analyse(sh, t) for t in range(sh.n)}
    g0 = min(lc.SET2["gaps"])
    rows = []
    pool = {t: tiles_at(sh, A, t, ver) for t in range(g0, sh.n - g0)}
    for t in range(g0, sh.n - g0):
        f, wf, info = frame_2c(sh, A, t, ver, (H, W), pool)
        m_lin, truth = b.lin_of(codes[t]), L["base"][t]
        o = f(m_lin) if f else m_lin
        row = {"t": t, "v_info": info}
        if rec["pane"]:
            vis = (L["matte"] > 0.5) & (L["spec"][t].max(-1) > 0.02 * np.maximum(truth.max(-1), 1e-3))
            if vis.any():
                yt = np.log2(lc.lum(truth)[vis])
                row["err_master"] = float(np.abs(np.log2(lc.lum(m_lin)[vis]) - yt).mean())
                row["err_out"] = float(np.abs(np.log2(lc.lum(o)[vis]) - yt).mean())
                a_share = (L["spec"][t] @ mc.Y) / np.maximum(lc.lum(m_lin), 1e-6)
                row["recall"] = r2.recall_row(wf, vis, a_share, o, m_lin, truth)
            quiet = (L["matte"] < 0.05)
            row["change_outside_pane"] = float(np.abs(np.log2(lc.lum(o)[quiet]) - np.log2(lc.lum(m_lin)[quiet])).mean())
        else:
            row["change"] = float(np.abs(np.log2(lc.lum(o)) - np.log2(lc.lum(m_lin))).mean())
            row["W_over_0_5"] = float((wf > 0.5).mean())
        rows.append(row)
    res = {"id": rid, "pane": bool(rec["pane"]), "ver": ver, "sha": set_sha(ver), "rows": rows}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def cmd_comp(a):
    from concurrent.futures import ProcessPoolExecutor
    ids = a.items or [json.loads(l)["id"] for l in open(mc.MNT + "/rudra_reflection_composites_1_5/recipes.jsonl",
                                                         encoding="utf-8") if json.loads(l)["split"] == "val"]
    todo = [i for i in ids if not (OUT / a.ver / "items" / f"comp_{i}.json").exists()][:a.workers * a.per_call]
    with ProcessPoolExecutor(a.workers) as ex:
        for r in ex.map(comp_item, todo, [a.ver] * len(todo)):
            print(" ", r["id"], flush=True)
    return 0


# ---------------------------------------------------------------- real clips and hybrids (dev)


def cmd_real(a):
    from step10_flicker import frames as movie_frames
    t0 = time.time()
    ver = a.ver
    tag = Path(a.movie).stem + (f"_hyb{a.hybrid}" if a.hybrid is not None else "")
    fdir = OUT / ver / "frames"
    fdir.mkdir(parents=True, exist_ok=True)
    plate = list(movie_frames(Path(a.movie), 960))
    H, W = plate[0].shape[:2]
    n = len(plate)
    ev, gmin = lc.SET2["every"], min(lc.SET2["gaps"])
    ts = [t for t in range(0, n, ev) if t - gmin >= 0 and t + gmin < n]
    todo = [t for t in ts if not (fdir / f"{tag}_t{t:03d}.json").exists()]
    if not todo:
        return 0
    spec = matte = None
    if a.hybrid is not None:
        import step9_baselines as b9
        im = cv2.imread(a.refl, cv2.IMREAD_UNCHANGED)
        hdr = b9.decode_hdr_u16(im[..., ::-1], b9.storage_for(Path(a.refl).parent)).astype(np.float32)
        spec, info = mc.hybrid_reflection(plate, np.maximum(hdr, 0), 20261211 + a.hybrid)
        codes = [gc.to_sdr(b.lin_of(plate[i]) + spec[i]) for i in range(n)]
        matte = info["matte"]
    else:
        codes = plate
    sh = r2.shot_cached(tag, codes)
    inside = b.window_mask(b.CENTRE, W, H) > 0.99
    # Pass 1: every measured frame's accepted tiles (Experiment 2's analysis), cached, so that each frame's motion
    # can pool frames ahead of it. Pass 2: the layers.
    tf = OUT / ver / "tiles" / f"{tag}.json"
    tf.parent.mkdir(parents=True, exist_ok=True)
    pool = {int(k): [(np.array(v), E, g) for v, E, g in tl] for k, tl in
            (json.loads(tf.read_text(encoding="utf-8")).items() if tf.exists() else [])}
    A = {}
    for t in [t for t in ts if t not in pool]:
        if a.budget and time.time() - t0 > a.budget:
            tf.write_text(json.dumps({k: [(list(map(float, v)), E, g) for v, E, g in tl] for k, tl in pool.items()}), encoding="utf-8")
            print(f"  budget reached in pass 1 at t={t}: run again", flush=True)
            return 3
        for u in sorted({t} | {t + s * g for g in lc.SET2["gaps"] for s in (-1, 1)}):
            if 0 <= u < n and u not in A:
                A[u] = lc.analyse(sh, u)
        pool[t] = tiles_at(sh, A, t, ver)
        sh.mot.clear()
        for u in [u for u in A if u < t + ev - max(lc.SET2["gaps"])]:
            A.pop(u)
    tf.write_text(json.dumps({k: [(list(map(float, v)), E, g) for v, E, g in tl] for k, tl in pool.items()}), encoding="utf-8")
    A = {}
    for t in todo:
        if a.budget and time.time() - t0 > a.budget:
            print(f"  budget reached at t={t}: run again", flush=True)
            return 3
        A[t] = {"sig": mc.sigma_at(sh.curve, sh.Yh[t]) if sh.curve is not None else np.full((sh.h, sh.w), 1e-3, np.float32)}
        f, wf, info = frame_2c(sh, A, t, ver, (H, W), pool)
        sh.mot.clear()
        m_lin = b.lin_of(codes[t])
        o = f(m_lin) if f else m_lin
        row = {"t": t, "ver": ver, "sha": set_sha(ver), "v_info": info}
        if spec is None:
            dd = np.abs(np.log2(lc.lum(o)[inside]) - np.log2(lc.lum(m_lin)[inside]))
            row.update(change=float(dd.mean()), over01=float((dd > 0.1).mean()), W_over_0_5=float((wf[inside] > 0.5).mean()))
        else:
            tr = b.lin_of(plate[t])
            vis = (matte > 0.5) & (spec[t].max(-1) > 0.02 * np.maximum(tr.max(-1), 1e-3))
            if vis.any():
                yt = np.log2(lc.lum(tr)[vis])
                row["err_master"] = float(np.abs(np.log2(lc.lum(m_lin)[vis]) - yt).mean())
                row["err_out"] = float(np.abs(np.log2(lc.lum(o)[vis]) - yt).mean())
                a_share = (spec[t] @ mc.Y) / np.maximum(lc.lum(m_lin), 1e-6)
                row["recall"] = r2.recall_row(wf, vis, a_share, o, m_lin, tr)
            quiet = (matte > 0.5) & ~vis
            if quiet.sum() > 500:
                row["quiet_change"] = float(np.abs(np.log2(lc.lum(o)[quiet]) - np.log2(lc.lum(m_lin)[quiet])).mean())
        (fdir / f"{tag}_t{t:03d}.json").write_text(json.dumps(row), encoding="utf-8")
        print(f"  {tag} t={t} v={info.get('v')} {({k: row[k] for k in row if k in ('change', 'W_over_0_5', 'err_master', 'err_out', 'quiet_change')})}"
              f" ({time.time() - t0:.0f} s)", flush=True)
        A.pop(t)
    return 0


# ---------------------------------------------------------------- summary


def _m(v):
    v = [x for x in v if x is not None]
    return float(np.mean(v)) if v else None


def cmd_summary(a):
    d = OUT / a.ver
    summ = {"ver": a.ver, "settings": VERSIONS[a.ver], "sha": set_sha(a.ver), "real": {}, "hybrid": {}}
    rows = {}
    for f in sorted((d / "frames").glob("*.json")):
        rows.setdefault(f.stem.rsplit("_t", 1)[0], []).append(json.loads(f.read_text(encoding="utf-8")))
    nb = len(r2.MEASURE["bins"]) - 1
    for tag, rr in rows.items():
        est = _m([1.0 if r["v_info"].get("v") is not None and "inlier_share" in r["v_info"] else 0.0 for r in rr])
        if "_hyb" not in tag:
            summ["real"][tag] = {"frames": len(rr), "motion_tested_share": est,
                                 **{k: _m([r.get(k) for r in rr]) for k in ("W_over_0_5", "change", "over01")}}
        else:
            em, eo = _m([r.get("err_master") for r in rr]), _m([r.get("err_out") for r in rr])
            summ["hybrid"][tag] = {"frames": len(rr), "err_master": em, "err_out": eo, "ratio": eo / em if em else None,
                                   "quiet_change": _m([r.get("quiet_change") for r in rr]),
                                   "bins": r2.pooled_bins([r["recall"] for r in rr if "recall" in r], nb)}
    items = [json.loads(f.read_text(encoding="utf-8")) for f in sorted((d / "items").glob("comp_*.json"))]
    if items:
        pane = [it for it in items if it["pane"]]
        em = [r["err_master"] for it in pane for r in it["rows"] if "err_master" in r]
        eo = [r["err_out"] for it in pane for r in it["rows"] if "err_out" in r]
        per = [(_m([r.get("err_out") for r in it["rows"]]) or 0) / max(_m([r.get("err_master") for r in it["rows"]]) or 1e-9, 1e-9)
               for it in pane if _m([r.get("err_master") for r in it["rows"]])]
        v_est = [1.0 if "inlier_share" in r["v_info"] and r["v_info"]["inlier_share"] >= VERSIONS[a.ver]["v_inlier_share"] else 0.0
                 for it in pane for r in it["rows"]]
        summ["comp"] = {"clips": len(items), "with_pane": len(pane),
                        "err_master": float(np.mean(em)), "err_out": float(np.mean(eo)),
                        "G1_ratio": float(np.mean(eo) / np.mean(em)),
                        "G1_clips_improved": float(np.mean([p < 1 for p in per])),
                        "motion_established_share_pane_frames": float(np.mean(v_est)),
                        "change_outside_pane": _m([r.get("change_outside_pane") for it in pane for r in it["rows"]]),
                        "no_pane_change": _m([r.get("change") for it in items if not it["pane"] for r in it["rows"]]),
                        "no_pane_W_over_0_5": _m([r.get("W_over_0_5") for it in items if not it["pane"] for r in it["rows"]]),
                        "bins": r2.pooled_bins([r["recall"] for it in pane for r in it["rows"] if "recall" in r], nb)}
    (d / "summary.json").write_text(json.dumps(summ, indent=1), encoding="utf-8")
    print(json.dumps(summ, indent=1))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("comp", "real", "summary"))
    ap.add_argument("--ver", required=True, choices=sorted(VERSIONS))
    ap.add_argument("--movie")
    ap.add_argument("--hybrid", type=int)
    ap.add_argument("--refl", default="")
    ap.add_argument("--items", nargs="*", default=[])
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--per-call", type=int, default=4)
    ap.add_argument("--budget", type=float, default=0.0)
    a = ap.parse_args(argv)
    return {"comp": cmd_comp, "real": cmd_real, "summary": cmd_summary}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
