#!/usr/bin/env python3
"""A banding index after the design of Netflix's CAMBI (Tandon et al., "CAMBI: Contrast-aware Multiscale Banding
Index", PCS 2021): own implementation from the paper's description, for Step 15 when no libvmaf is at hand. It is
NOT numerically comparable with libvmaf's CAMBI; it ranks the same kind of artefact (flat areas meeting at small
steps), so it is used only to compare two renders of the same frames.

On a 10-bit luma plane:
  1. five scales (2x2 means, rounded to whole codes): dither and fine noise average away at the coarser scales, so
     bands hidden under them show again there
  2. at each scale a flat mask: pixels whose 7x7 neighbourhood is mostly zero-derivative (both neighbours equal) -
     texture is not banding
  3. per flat pixel at level v, in a window (65 px at 3840 wide, scaled with the width): p(v) and p(v +- d) for steps
     d = 1..4 codes among the window's flat pixels; c = max over d of  d * p(v) p(v+-d) / (p(v) + p(v+-d))
     (a band edge: two flat levels a small step apart, both well represented; larger visible steps weigh more)
  4. per scale the mean of the top 20 % of c over the frame; the index is the mean over scales x 100
numpy + OpenCV; deterministic.
"""
from __future__ import annotations

import numpy as np
import cv2

STEPS = (1, 2, 3, 4)
TOP = 0.2
SCALES = 5


def _flat_mask(L: np.ndarray, win: int = 7) -> np.ndarray:
    dz = np.zeros(L.shape, np.float32)
    dz[:-1, :-1] = ((L[:-1, :-1] == L[1:, :-1]) & (L[:-1, :-1] == L[:-1, 1:])).astype(np.float32)
    frac = cv2.blur(dz, (win, win), borderType=cv2.BORDER_REFLECT)
    return frac >= 0.5


def _down(L: np.ndarray) -> np.ndarray:
    h, w = (L.shape[0] // 2) * 2, (L.shape[1] // 2) * 2
    Lf = L[:h, :w].astype(np.float32)
    Ld = 0.25 * (Lf[0::2, 0::2] + Lf[1::2, 0::2] + Lf[0::2, 1::2] + Lf[1::2, 1::2])
    return np.rint(Ld).astype(np.int32)


def _scale_c(L: np.ndarray, M: np.ndarray, win: int) -> np.ndarray:
    """c per pixel at one scale. Each level is worked only in the box (plus half a window) where it and its
    neighbours within the largest step occur: the same numbers as the whole frame, much faster on banded skies."""
    c = np.zeros(L.shape, np.float32)
    if not M.any():
        return c
    k = (win, win)
    half = win // 2 + 1
    Mf = M.astype(np.float32)
    levels = np.unique(L[M])
    present = set(int(v) for v in levels)
    Lm = np.where(M, L, -10**6)
    # each level's box, from one sort of the flat pixels
    ys, xs = np.nonzero(M)
    lv = L[ys, xs]
    order = np.argsort(lv, kind="stable")
    lv, ys, xs = lv[order], ys[order], xs[order]
    starts = np.flatnonzero(np.r_[True, lv[1:] != lv[:-1]])
    ymin, ymax = np.minimum.reduceat(ys, starts), np.maximum.reduceat(ys, starts)
    xmin, xmax = np.minimum.reduceat(xs, starts), np.maximum.reduceat(xs, starts)
    box = {int(lv[s0]): (ymin[i], ymax[i], xmin[i], xmax[i]) for i, s0 in enumerate(starts)}
    H, W = L.shape
    for v in levels:
        v = int(v)
        y0, y1, x0, x1 = box[v]
        r0, r1 = max(0, y0 - half - win), min(H, y1 + half + win + 1)
        c0, c1 = max(0, x0 - half - win), min(W, x1 + half + win + 1)
        Lc, Mc = Lm[r0:r1, c0:c1], Mf[r0:r1, c0:c1]
        sel = Lc == v
        N = np.maximum(cv2.blur(Mc, k, borderType=cv2.BORDER_REFLECT), 1e-6)[sel]
        frac = lambda u: cv2.blur((Lc == u).astype(np.float32), k, borderType=cv2.BORDER_REFLECT)[sel] / N
        pv = frac(v)
        best = np.zeros_like(pv)
        for d in STEPS:
            for u in (v - d, v + d):
                if u in present:
                    pu = frac(u)
                    best = np.maximum(best, d * pv * pu / np.maximum(pv + pu, 1e-6))
        c[r0:r1, c0:c1][sel] = best
    return c


def banding_index(luma10: np.ndarray) -> float:
    """luma10: (H, W) integer 10-bit plane. Higher = more visible banding."""
    L = np.asarray(luma10).astype(np.int32)
    win = max(5, int(round(65 * L.shape[1] / 3840.0)) | 1)
    vals = []
    for s in range(SCALES):
        if min(L.shape) < 2 * win:
            break
        c = _scale_c(L, _flat_mask(L), win).ravel()
        n = max(1, int(round(TOP * c.size)))
        vals.append(float(np.partition(c, c.size - n)[-n:].mean()))
        L = _down(L)
    return 100.0 * float(np.mean(vals)) if vals else 0.0
