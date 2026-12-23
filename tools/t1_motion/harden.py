"""T1e (reports/t1_motion/RESULTS.md, section 14): core's corner tracker, hardened against a second, compact motion
(a mover), with a support figure. Prototyped on core's own primitives through corner_cpp; ported to native/core only
if it passes.

    H, info = h_corner_e(g_t, g_k)       # as corner_cpp.h_corner, plus info: split, support, inliers
"""
from __future__ import annotations

import hashlib
import json

import numpy as np

import corner_cpp as cc

SET_E = {"version": "e1",
         "back_max_px": 0.5,         # T1d's both-ways test
         "affine_px": 0.5,           # affine RANSAC threshold on H's inliers
         "affine_iters": 400,
         "second_min_share": 0.2,    # the second group must hold this share of H's inliers ...
         "second_min_pts": 12,       # ... and at least this many
         "disagree_px": 1.0,         # the two affine models must differ by more than this (mean over the inliers)
         "compact_max": 0.30,        # a group whose bounding box covers under this share of the frame is compact
         "refit_px": 1.0,            # the background's matches: within this of its affine model
         "grid": [8, 5],             # the support grid
         "seed": 20261212,
         "split": False,             # the second-motion split (section 15: off; it never helped on the dev clips)
         "support_low": 0.35}        # support under this: H follows something compact, flagged


def set_hash(s: dict = SET_E) -> str:
    return hashlib.sha256(json.dumps(s, sort_keys=True).encode()).hexdigest()[:12]


def matches(a: np.ndarray, b: np.ndarray, s: dict = SET_E):
    """T1d's matches: corners of a, tracked into b and back, kept within back_max_px."""
    p = cc.corners(a)
    if len(p) < 12:
        return None
    q, ok = cc.track(a, b, p)
    back, ok2 = cc.track(b, a, q)
    keep = ok & ok2 & (np.linalg.norm((back - p).astype(np.float32), axis=1) < np.float32(s["back_max_px"]))
    return p[keep], q[keep]


def _affine_fit(src: np.ndarray, dst: np.ndarray) -> np.ndarray | None:
    X = np.hstack([src.astype(np.float64), np.ones((len(src), 1))])
    A, *_ = np.linalg.lstsq(X, dst.astype(np.float64), rcond=None)
    return A.T if np.all(np.isfinite(A)) else None             # 2 x 3


def _affine_apply(A: np.ndarray, p: np.ndarray) -> np.ndarray:
    return p.astype(np.float64) @ A[:, :2].T + A[:, 2]


def affine_ransac(src: np.ndarray, dst: np.ndarray, s: dict, rng: np.random.Generator):
    n = len(src)
    if n < 3:
        return None, np.zeros(n, bool)
    best, best_in = None, np.zeros(n, bool)
    for _ in range(s["affine_iters"]):
        idx = rng.choice(n, 3, replace=False)
        a, b, c = src[idx].astype(np.float64)
        if abs((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])) < 1.0:
            continue                                            # near-collinear
        A = _affine_fit(src[idx], dst[idx])
        if A is None:
            continue
        inl = np.linalg.norm(_affine_apply(A, src) - dst, axis=1) <= s["affine_px"]
        if inl.sum() > best_in.sum():
            best, best_in = A, inl
    if best is not None and best_in.sum() >= 3:
        best = _affine_fit(src[best_in], dst[best_in])
    return best, best_in


def _bbox_share(p: np.ndarray, w: int, h: int) -> float:
    return float(np.ptp(p[:, 0]) * np.ptp(p[:, 1]) / (w * h)) if len(p) else 0.0


def support(p: np.ndarray, w: int, h: int, s: dict = SET_E) -> float:
    """Share of the grid's cells holding at least one of the points."""
    cols, rows = s["grid"]
    if not len(p):
        return 0.0
    cx = np.clip((p[:, 0] * cols / w).astype(int), 0, cols - 1)
    cy = np.clip((p[:, 1] * rows / h).astype(int), 0, rows - 1)
    return len(set(zip(cx.tolist(), cy.tolist()))) / (cols * rows)


def h_corner_e(a: np.ndarray, b: np.ndarray, s: dict = SET_E):
    """Homography a -> b: T1d's, unless its inliers hold two motions of which one is compact; then refitted on the
    other one's matches. Returns (H or None, info)."""
    h, w = a.shape
    info = {"split": False, "support": 0.0, "inliers": 0}
    m = matches(a, b, s)
    if m is None or len(m[0]) < 12:
        return None, info
    src, dst = m
    H, mask = cc.ransac(src, dst)
    if H is None:
        return None, info
    I = np.nonzero(mask)[0]
    rng = np.random.default_rng(s["seed"])
    A1, S1 = affine_ransac(src[I], dst[I], s, rng) if s["split"] else (None, None)
    need = max(s["second_min_pts"], int(np.ceil(s["second_min_share"] * len(I))))
    if A1 is not None:
        R = I[~S1]
        if len(R) >= need:
            A2, S2r = affine_ransac(src[R], dst[R], s, rng)
            G1, G2 = I[S1], R[S2r]
            if A2 is not None and len(G2) >= need:
                gap = float(np.linalg.norm(_affine_apply(A1, src[I]) - _affine_apply(A2, src[I]), axis=1).mean())
                c1 = _bbox_share(src[G1], w, h) < s["compact_max"]
                c2 = _bbox_share(src[G2], w, h) < s["compact_max"]
                info.update({"gap_px": gap, "bbox": [_bbox_share(src[G1], w, h), _bbox_share(src[G2], w, h)]})
                if gap > s["disagree_px"] and c1 != c2:
                    Ab = A2 if c1 else A1                       # the background: the group that is not compact
                    mover = set((G1 if c1 else G2).tolist())
                    cand = np.array([i for i in range(len(src)) if i not in mover and
                                     np.linalg.norm(_affine_apply(Ab, src[i:i + 1])[0] - dst[i]) <= s["refit_px"]])
                    if len(cand) >= 12:
                        H1, m1 = cc.ransac(src[cand], dst[cand])
                        if H1 is not None and m1.sum() >= 12:
                            H, I = H1, cand[m1]
                            info["split"] = True
    info["support"] = support(src[I], w, h, s)
    info["low_support"] = info["support"] < s["support_low"]
    info["inliers"] = int(len(I))
    return H, info
