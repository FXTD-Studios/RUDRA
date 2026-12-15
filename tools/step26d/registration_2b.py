#!/usr/bin/env python3
"""Step 26d, Experiment 2b: background-constrained dense registration (research, development data only;
reports/step26d/RESULTS_EXP2B.md, whose section 0 registered the success measure before this file was written).

Experiment 2 (layer_coherence.py, settings v11) builds the layer image S_t = Y_t - B_t from neighbours brought onto t
by the background's corner homography. Its probes showed that homography leaving residue of 3-14 % of a pixel's light
on edges, above most reflections (2-5 %). 2b keeps Experiment 2 as it is downstream and changes one thing: the motion
that brings a neighbour onto t is the homography plus a dense correction D, constrained to stay the background's:
  - v2 (current): D is solved by Lucas-Kanade on float luminance (Y^(1/2.4)), linearised around the homography, its
    normal equations pooled by a wide Gaussian window (sigma_px) with a Tikhonov term, so D varies smoothly (as lens
    distortion, rolling shutter and the background's parallax do), fades to 0 without texture, and cannot follow a
    second layer's own picture, which the window averages away.
  - v1 (rejected on synthetic tests): D from the 8-bit dense flow (DIS) minus the homography, pooled the same way.
  - |D| is clamped to r_max_px, so a layer moving 5-40 px against the background (Experiment 2's composites) is never
    absorbed into B; without the correction it is the homography alone, as in Experiment 2.

    python tools/step26d/registration_2b.py real --movie tmp/step26d/dev/FoodMarket.mkv --ver v1 [--budget 150]
    python tools/step26d/registration_2b.py real --movie M --hybrid 0 --refl PNG --ver v1
    python tools/step26d/registration_2b.py comp --ver v1 [--items val_0003 ...] [--budget 150]
    python tools/step26d/registration_2b.py summary --ver v1
  --ver v0 is Experiment 2's own registration (layer_coherence.analyse, untouched) measured by this harness.
Runs are resumable: each measured frame (real) or clip (comp) is written as it finishes; run again until exit 0.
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

b, gc = mc.b, mc.gc
OUT = REPO / "reports" / "step26d" / "exp2b"
CACHE = REPO / "tmp" / "step26d" / "exp2b_cache"     # noise curves and 26b's S: independent of the registration

# Every version's settings, with the reason for each change (RESULTS_EXP2B.md section 5 repeats them).
# v1 (before any data): D from the 8-bit dense flow (DIS) minus the homography, r_max 1.5 px, sigma 8 px (half size;
#   16 px full), fb 1.0 px, gradient floor 4 codes. Rejected on the synthetic tests only: on a background wobbling
#   0.8 px it took R90 from 15.5 % to 13.4 % only, and even the raw unconstrained flow reached 11.4 % (floor 5.6 %
#   without the wobble): DIS on 8-bit half-size luma does not resolve sub-pixel motion. Kept for the record.
# v2 (synthetic tests only, before any dev data): D solved by Lucas-Kanade on float luminance around the homography
#   (lk_refine). Probed on the synthetic wobble at sigma 4/8 and lam 1e-5/1e-4: sigma 8, lam 1e-4 gave R90 7.6 %,
#   edge median 2.1 % (v0 15.5 % and 7.7 %), and no change without the wobble. Frozen here before any dev data.
VERSIONS = {
    "v0": None,                                            # Experiment 2's registration (layer_coherence v11)
    "v1": {"r_max_px": 1.5, "sigma_px": 8.0, "fb_max_px": 1.0, "grad_floor": 4.0},
    "v2": {"method": "lk", "sigma_px": 8.0, "lam": 1e-4, "iters": 3, "r_max_px": 1.5},
}
MEASURE = {"floor_y": 0.01, "edge_top": 0.10, "edge_sigma": 1.0, "bins": [0.0, 0.05, 0.10, 0.20, 1e9]}


def set_sha(ver: str) -> str:
    return hashlib.sha256(json.dumps([VERSIONS[ver], MEASURE, lc.SET2, mc.SET], sort_keys=True).encode()).hexdigest()[:16]


# ---------------------------------------------------------------- the registration


def bg_map(sh: "mc.Shot", t: int, k: int, s: dict | None):
    """Neighbour k's coordinates for each pixel of t under the background's motion: the corner homography (ECC if it
    fails), plus 2b's constrained dense correction when s is given. None when no homography was found."""
    m, wp = sh.motion(t, k), sh.warps(t, k)
    bgw = wp["H_feat"] or wp["H_ecc"]
    if bgw is None or s is None:
        return bgw
    if s.get("method") == "lk":
        return lk_refine(sh, t, k, bgw, s)
    xx, yy = mc.grid(sh.h, sh.w)
    r = m["F"] - np.stack([bgw[0] - xx, bgw[1] - yy], -1)
    g = sh.g[t].astype(np.float32)
    gm = np.hypot(cv2.Sobel(g, cv2.CV_32F, 1, 0, ksize=3), cv2.Sobel(g, cv2.CV_32F, 0, 1, ksize=3)) / 8.0
    ok = (m["fb"] < s["fb_max_px"]) & (np.linalg.norm(r, axis=-1) <= s["r_max_px"]) & np.isfinite(bgw[0])
    wgt = (ok * np.clip(gm / s["grad_floor"], 0, 1)).astype(np.float32)
    r = np.where(ok[..., None], r, 0).astype(np.float32)
    den = cv2.GaussianBlur(wgt, (0, 0), s["sigma_px"])
    D = np.stack([cv2.GaussianBlur(wgt * r[..., c], (0, 0), s["sigma_px"]) for c in range(2)], -1) / \
        np.maximum(den, 1e-6)[..., None]
    D *= np.clip(den / 0.05, 0, 1)[..., None]               # no votes nearby: fade to the homography alone
    n = np.linalg.norm(D, axis=-1, keepdims=True)
    D *= np.minimum(1.0, s["r_max_px"] / np.maximum(n, 1e-6))
    return (bgw[0] + D[..., 0]).astype(np.float32), (bgw[1] + D[..., 1]).astype(np.float32)


def lk_refine(sh: "mc.Shot", t: int, k: int, bgw, s: dict):
    """v2: the correction D solved directly on float luminance (display-like, Y^(1/2.4)), not taken from the 8-bit
    dense flow: Lucas-Kanade linearised around the homography, normal equations pooled by a Gaussian window
    (sigma_px) with a Tikhonov term (lam, in the window's gradient energy units) so D fades to 0 without texture,
    iterated, and clamped to r_max_px. A layer moving its own way is one more term the wide window averages away."""
    It = np.power(np.maximum(sh.Yh[t], 0), 1 / 2.4).astype(np.float32)
    Ik = np.power(np.maximum(sh.Yh[k], 0), 1 / 2.4).astype(np.float32)
    mx, my = bgw[0].copy(), bgw[1].copy()
    G = lambda a: cv2.GaussianBlur(a, (0, 0), s["sigma_px"])  # noqa: E731
    for _ in range(s["iters"]):
        Iw = mc.remap(Ik, mx, my)
        ok = np.isfinite(Iw)
        Iw0 = np.where(ok, Iw, It)
        gx = cv2.Sobel(Iw0, cv2.CV_32F, 1, 0, ksize=3) / 8
        gy = cv2.Sobel(Iw0, cv2.CV_32F, 0, 1, ksize=3) / 8
        e = np.where(ok, It - Iw0, 0).astype(np.float32)
        w = ok.astype(np.float32)
        sxx, sxy, syy = G(w * gx * gx), G(w * gx * gy), G(w * gy * gy)
        sxe, sye = G(w * gx * e), G(w * gy * e)
        lam = s["lam"]
        a, bb, d = sxx + lam, sxy, syy + lam
        det = np.maximum(a * d - bb * bb, 1e-12)
        dx, dy = (d * sxe - bb * sye) / det, (a * sye - bb * sxe) / det
        mx, my = mx + dx, my + dy
    Dx, Dy = mx - bgw[0], my - bgw[1]
    n = np.hypot(Dx, Dy)
    f = np.minimum(1.0, s["r_max_px"] / np.maximum(n, 1e-6))
    return (bgw[0] + Dx * f).astype(np.float32), (bgw[1] + Dy * f).astype(np.float32)


def analyse(sh: "mc.Shot", t: int, ver: str) -> dict:
    """layer_coherence.analyse with the background motion from bg_map. v0 calls Experiment 2's own function.
    Also returns 'bgonly' (diagnostic, added after v0's first FoodMarket frames, not part of the registered gate):
    pixels where every neighbour's dense flow agrees with the homography within 0.5 px, forward-backward reliable.
    It uses only the shared motions, so it is the same mask for every version."""
    bgonly = np.ones((sh.h, sh.w), bool)
    xx0, yy0 = mc.grid(sh.h, sh.w)
    for k in sh.neighbours(t):
        m, wp = sh.motion(t, k), sh.warps(t, k)
        hw = wp["H_feat"] or wp["H_ecc"]
        if hw is None:
            bgonly[:] = False
            break
        r = np.linalg.norm(m["F"] - np.stack([hw[0] - xx0, hw[1] - yy0], -1), axis=-1)
        bgonly &= (r < 0.5) & (m["fb"] < mc.SET["fb_max_px"]) & np.isfinite(hw[0])
    if VERSIONS[ver] is None:
        return {**lc.analyse(sh, t), "bgonly": bgonly}
    s = VERSIONS[ver]
    h, w = sh.h, sh.w
    xx, yy = mc.grid(h, w)
    sig = mc.sigma_at(sh.curve, sh.Yh[t]) if sh.curve is not None else np.full((h, w), 1e-3, np.float32)
    cnt = {c: np.zeros((h, w), np.float32) for c in ("static", "scene", "invalid", "two")}
    stack = [sh.Yh[t]]
    tau = mc.SET["tau"]
    for k in sh.neighbours(t):
        m, wp = sh.motion(t, k), sh.warps(t, k)
        bgw = bg_map(sh, t, k, s)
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
        stack.append(np.where(static | two, yk, np.inf).astype(np.float32))
    st = np.stack(stack)
    srt = np.sort(st, 0)
    valid = np.isfinite(st).sum(0)
    q = np.take_along_axis(srt, np.minimum(1, valid - 1)[None], 0)[0]
    base = np.minimum(np.where(np.isfinite(q), q, sh.Yh[t]), sh.Yh[t])
    for key in [key for key in sh.mot if key[0] <= t]:
        del sh.mot[key]
    return {"counts": cnt, "n": len(sh.neighbours(t)), "S": (sh.Yh[t] - base).astype(np.float32),
            "base": base.astype(np.float32), "sig": sig, "bgonly": bgonly}


# ---------------------------------------------------------------- the registered measures (RESULTS_EXP2B.md, 0)


def residue(S: np.ndarray, Yh: np.ndarray, region: np.ndarray) -> dict:
    """M1 on one frame: R90 and the edge median of rho = S/Y over region & Y >= floor (half size)."""
    reg = region & (Yh >= MEASURE["floor_y"])
    if reg.sum() < 100:
        return {}
    rho = S / np.maximum(Yh, 1e-6)
    ys = cv2.GaussianBlur(Yh.astype(np.float32), (0, 0), MEASURE["edge_sigma"])
    gm = np.hypot(cv2.Sobel(ys, cv2.CV_32F, 1, 0, ksize=3), cv2.Sobel(ys, cv2.CV_32F, 0, 1, ksize=3))
    edge = reg & (gm >= np.percentile(gm[reg], 100 * (1 - MEASURE["edge_top"])))
    return {"R90": float(np.percentile(rho[reg], 90)), "edge_median": float(np.median(rho[edge])),
            "median": float(np.median(rho[reg]))}


def strength_bins(a: np.ndarray) -> np.ndarray:
    return np.clip(np.digitize(a, MEASURE["bins"]) - 1, 0, len(MEASURE["bins"]) - 2)


def recall_row(C, vis, a_share, out_o, m_lin, truth_lin) -> dict:
    """M2 on one frame: per strength bin, pixel count, share with C2 > 0.5, error of master and own x C2."""
    row = {}
    bins = strength_bins(a_share)
    yt = np.log2(lc.lum(truth_lin))
    em, eo = np.abs(np.log2(lc.lum(m_lin)) - yt), np.abs(np.log2(lc.lum(out_o)) - yt)
    for i in range(len(MEASURE["bins"]) - 1):
        p = vis & (bins == i)
        n = int(p.sum())
        row[f"b{i}"] = {"n": n, "C_over_0_5": float((C[p] > 0.5).mean()) if n else None,
                        "err_master": float(em[p].mean()) if n else None, "err_own": float(eo[p].mean()) if n else None}
    return row


# ---------------------------------------------------------------- real clips and hybrids (dev)


def shot_cached(tag: str, codes) -> "mc.Shot":
    sh = mc.Shot(codes)
    f = CACHE / f"{tag}_curve.npy"
    if f.exists():
        sh.curve = np.load(f)
    else:
        sh.calibrate()
        CACHE.mkdir(parents=True, exist_ok=True)
        if sh.curve is not None:
            np.save(f, sh.curve)
        sh.mot.clear()
    return sh


def s26_cached(tag: str, codes, ts, t0, budget) -> dict | None:
    """Step 26b's S (forced on) at the measured frames, float16 on disk; None if the budget ran out first."""
    f = CACHE / f"{tag}_s26.npz"
    if f.exists():
        z = np.load(f)
        return {int(k[1:]): z[k].astype(np.float32) for k in z.files}
    if budget and time.time() - t0 > 0.2 * budget:
        return None
    S26, _ = mc.s26b(codes, b.CENTRE, force=True)
    CACHE.mkdir(parents=True, exist_ok=True)
    np.savez(f, **{f"t{t}": S26[t].astype(np.float16) for t in ts})
    return {t: S26[t] for t in ts}


def cmd_real(a) -> int:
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
    def done(t):
        f = fdir / f"{tag}_t{t:03d}.json"
        return f.exists() and "residue_bgonly" in f.read_text(encoding="utf-8")
    todo = [t for t in ts if not done(t)]   # rows written before the diagnostic existed are recomputed in full
    if not todo:
        return 0
    spec = matte = None
    if a.hybrid is not None:
        import step9_baselines as b9
        im = cv2.imread(a.refl, cv2.IMREAD_UNCHANGED)
        hdr = b9.decode_hdr_u16(im[..., ::-1], b9.storage_for(Path(a.refl).parent)).astype(np.float32)
        spec, info = mc.hybrid_reflection(plate, np.maximum(hdr, 0), 20261211 + a.hybrid)   # Experiment 2's seed
        codes = [gc.to_sdr(b.lin_of(plate[i]) + spec[i]) for i in range(n)]
        matte = info["matte"]
    else:
        codes = plate
    sh = shot_cached(tag, codes)
    S26 = s26_cached(tag, codes, ts, t0, a.budget)
    if S26 is None:
        print("  26b's S computed next run (budget)", flush=True)
        return 3
    inside = b.window_mask(b.CENTRE, W, H) > 0.99
    inside_h = mc.half(inside.astype(np.float32)) > 0.5
    A = {}
    for t in todo:
        if a.budget and time.time() - t0 > a.budget:
            print(f"  budget reached at t={t}: run again", flush=True)
            return 3
        for u in sorted({t} | {t + s * g for g in lc.SET2["gaps"] for s in (-1, 1)}):
            if 0 <= u < n and u not in A:
                A[u] = analyse(sh, u, ver)
        C, info = lc.confidence2(sh, A, t, None, (H, W))
        m_lin = b.lin_of(codes[t])
        out_g = m_lin - S26[t] * C[..., None]
        out_o = lc.apply_own(m_lin, A[t], C, (H, W))
        row = {"t": t, "ver": ver, "sha": set_sha(ver),
               "tiles_on": sum(v for k, v in info.items() if k.startswith("tiles_on"))}
        row["share_bgonly"] = float(A[t]["bgonly"][inside_h].mean())
        if spec is None:
            row["residue"] = residue(A[t]["S"], sh.Yh[t], inside_h)
            row["residue_bgonly"] = residue(A[t]["S"], sh.Yh[t], inside_h & A[t]["bgonly"])
            for k, o in (("26b", m_lin - S26[t]), ("g26b", out_g), ("own", out_o)):
                dd = np.abs(np.log2(lc.lum(o)[inside]) - np.log2(lc.lum(m_lin)[inside]))
                row[f"change_{k}"], row[f"over01_{k}"] = float(dd.mean()), float((dd > 0.1).mean())
            row["C_over_0_5"] = float((C[inside] > 0.5).mean())
        else:
            tr = b.lin_of(plate[t])
            vis = (matte > 0.5) & (spec[t].max(-1) > 0.02 * np.maximum(tr.max(-1), 1e-3))
            a_share = (spec[t] @ mc.Y) / np.maximum(lc.lum(m_lin), 1e-6)
            row["recall"] = recall_row(C, vis, a_share, out_o, m_lin, tr)
            quiet = (matte > 0.5) & ~vis
            if quiet.sum() > 500:
                row["quiet_change_own"] = float(np.abs(np.log2(lc.lum(out_o)[quiet]) - np.log2(lc.lum(m_lin)[quiet])).mean())
            noglass = mc.half((cv2.dilate((matte > 0.05).astype(np.uint8), np.ones((9, 9), np.uint8)) == 0)
                              .astype(np.float32)) > 0.5
            row["residue_outside"] = residue(A[t]["S"], sh.Yh[t], noglass & inside_h)
            row["residue_bgonly"] = residue(A[t]["S"], sh.Yh[t], noglass & inside_h & A[t]["bgonly"])
        (fdir / f"{tag}_t{t:03d}.json").write_text(json.dumps(row), encoding="utf-8")
        print(f"  {tag} t={t} {json.dumps({k: v for k, v in row.items() if k in ('residue', 'C_over_0_5', 'change_own')})}"
              f" ({time.time() - t0:.0f} s)", flush=True)
        for u in [u for u in A if u < t + ev - max(lc.SET2["gaps"])]:
            A.pop(u)
    return 0


# ---------------------------------------------------------------- composites (dev)


def comp_item(rid: str, ver: str) -> dict:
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
    A = {t: analyse(sh, t, ver) for t in range(sh.n)}
    g0 = min(lc.SET2["gaps"])
    noglass = mc.half((cv2.dilate((L["matte"] > 0.05).astype(np.uint8), np.ones((9, 9), np.uint8)) == 0)
                      .astype(np.float32)) > 0.5
    rows = []
    for t in range(g0, sh.n - g0):
        C, _ = lc.confidence2(sh, A, t, None, (H, W))
        m_lin, truth = b.lin_of(codes[t]), L["base"][t]
        out_o = lc.apply_own(m_lin, A[t], C, (H, W))
        row = {"t": t, "residue_outside": residue(A[t]["S"], sh.Yh[t], noglass),
               "residue_bgonly": residue(A[t]["S"], sh.Yh[t], noglass & A[t]["bgonly"])}
        if rec["pane"]:
            vis = (L["matte"] > 0.5) & (L["spec"][t].max(-1) > 0.02 * np.maximum(truth.max(-1), 1e-3))
            a_share = (L["spec"][t] @ mc.Y) / np.maximum(lc.lum(m_lin), 1e-6)
            row["recall"] = recall_row(C, vis, a_share, out_o, m_lin, truth)
        else:
            row["win_C_over_0_5"] = float((C > 0.5).mean())
            row["change_own"] = float(np.abs(np.log2(lc.lum(out_o)) - np.log2(lc.lum(m_lin))).mean())
        rows.append(row)
    res = {"id": rid, "pane": bool(rec["pane"]), "ver": ver, "sha": set_sha(ver), "rows": rows}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def cmd_comp(a) -> int:
    from concurrent.futures import ProcessPoolExecutor
    ids = a.items or [json.loads(l)["id"] for l in open(mc.MNT + "/rudra_reflection_composites_1_5/recipes.jsonl",
                                                         encoding="utf-8") if json.loads(l)["split"] == "val"]
    todo = [i for i in ids if not (OUT / a.ver / "items" / f"comp_{i}.json").exists()]
    t0 = time.time()
    with ProcessPoolExecutor(max(1, a.workers)) as ex:
        futs = [ex.submit(comp_item, i, a.ver) for i in todo[:a.workers * a.per_call]]
        for f in futs:
            r = f.result()
            print(f"  {r['id']} ({time.time() - t0:.0f} s)", flush=True)
    return 0 if len(todo) <= a.workers * a.per_call else 3


# ---------------------------------------------------------------- summary


def _mean(v):
    v = [x for x in v if x is not None]
    return float(np.mean(v)) if v else None


def _median(v):
    v = [x for x in v if x is not None]
    return float(np.median(v)) if v else None


def cmd_summary(a) -> int:
    d = OUT / a.ver
    summ = {"ver": a.ver, "settings": VERSIONS[a.ver], "measure": MEASURE, "sha": set_sha(a.ver), "real": {}, "hybrid": {}}
    rows = {}
    for f in sorted((d / "frames").glob("*.json")):
        tag = f.stem.rsplit("_t", 1)[0]
        rows.setdefault(tag, []).append(json.loads(f.read_text(encoding="utf-8")))
    nb = len(MEASURE["bins"]) - 1
    for tag, rr in rows.items():
        if "_hyb" not in tag:
            summ["real"][tag] = {"frames": len(rr),
                                 **{f"res_{k}": _mean([r["residue"].get(k) for r in rr]) for k in ("R90", "edge_median", "median")},
                                 **{f"diag_bgonly_{k}": _mean([r["residue_bgonly"].get(k) for r in rr]) for k in ("R90", "edge_median")},
                                 "diag_share_bgonly": _mean([r.get("share_bgonly") for r in rr]),
                                 **{k: _mean([r.get(k) for r in rr]) for k in ("C_over_0_5", "change_own", "change_g26b",
                                                                              "change_26b", "over01_own", "over01_g26b")}}
        else:
            summ["hybrid"][tag] = {"frames": len(rr), "bins": pooled_bins([r["recall"] for r in rr], nb),
                                   "quiet_change_own": _mean([r.get("quiet_change_own") for r in rr]),
                                   **{f"res_out_{k}": _mean([r["residue_outside"].get(k) for r in rr]) for k in ("R90", "edge_median")}}
    items = [json.loads(f.read_text(encoding="utf-8")) for f in sorted((d / "items").glob("comp_*.json"))]
    if items:
        per = [{k: _mean([r["residue_outside"].get(k) for r in it["rows"]]) for k in ("R90", "edge_median")} for it in items]
        perb = [{k: _mean([r.get("residue_bgonly", {}).get(k) for r in it["rows"]]) for k in ("R90", "edge_median")} for it in items]
        pane = [it for it in items if it["pane"]]
        summ["comp"] = {"clips": len(items), "with_pane": len(pane),
                        "res_R90_median_over_clips": float(np.median([p["R90"] for p in per if p["R90"] is not None])),
                        "res_edge_median_over_clips": float(np.median([p["edge_median"] for p in per if p["edge_median"] is not None])),
                        "diag_bgonly_R90_median_over_clips": _median([p["R90"] for p in perb]),
                        "diag_bgonly_edge_median_over_clips": _median([p["edge_median"] for p in perb]),
                        "bins": pooled_bins([r["recall"] for it in pane for r in it["rows"]], nb),
                        "no_pane_win_C_over_0_5": _mean([r.get("win_C_over_0_5") for it in items if not it["pane"] for r in it["rows"]]),
                        "no_pane_change_own": _mean([r.get("change_own") for it in items if not it["pane"] for r in it["rows"]])}
    (d / "summary.json").write_text(json.dumps(summ, indent=1), encoding="utf-8")
    print(json.dumps(summ, indent=1))
    return 0


def pooled_bins(recs, nb):
    """Pixel-weighted pooling of per-frame bin rows."""
    out = {}
    for i in range(nb):
        rr = [r[f"b{i}"] for r in recs if r[f"b{i}"]["n"]]
        n = sum(r["n"] for r in rr)
        out[f"b{i}"] = {"range": MEASURE["bins"][i:i + 2], "pixels": n, **({k: float(sum(r[k] * r["n"] for r in rr) / n)
                        for k in ("C_over_0_5", "err_master", "err_own")} if n else {})}
    return out


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("real", "comp", "summary"))
    ap.add_argument("--ver", required=True, choices=sorted(VERSIONS))
    ap.add_argument("--movie")
    ap.add_argument("--hybrid", type=int)
    ap.add_argument("--refl", default="")
    ap.add_argument("--items", nargs="*", default=[])
    ap.add_argument("--workers", type=int, default=2)
    ap.add_argument("--per-call", type=int, default=1)
    ap.add_argument("--budget", type=float, default=0.0)
    a = ap.parse_args(argv)
    return {"real": cmd_real, "comp": cmd_comp, "summary": cmd_summary}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
