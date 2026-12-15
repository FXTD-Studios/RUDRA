#!/usr/bin/env python3
"""1.5 Step 27: flat skies (configs/experiments/step27_flat_skies_1_5.json). The reference for the study and, after a
pass, for core/clean_skies.

Step 15's deband acts where the picture moves by less than tau = 1.5 codes. A codec that flattened each block of a
smooth sky leaves block steps of 2-3 codes there, which survive it. Here the threshold rises to tau_flat only where
the picture is flat (most neighbour steps under half a code: codec blocks, not grain or texture), so edges and
detail see exactly Step 15's filter. tau_flat = tau is Step 15's filter bit for bit.

Units: the SDR as float 8-bit codes (0..255) whatever the source depth; a 10-bit source's steps are 0.25 codes.
numpy + OpenCV; deterministic.
"""
from __future__ import annotations

import numpy as np
import cv2

import step15_clean as cl

TAU = 1.5                 # Step 15's frozen tau, unchanged outside flat areas
FLAT_STEP = 0.5           # codes: a neighbour step below this counts as "no step"
MASK_R1920 = 8            # the flat mask's window radius at 1920 wide
W709 = np.array([0.2126, 0.7152, 0.0722])


def mask_radius(width: int) -> int:
    return max(2, int(round(MASK_R1920 * width / 1920.0)))


def flat_mask(codes: np.ndarray, frac: float, radius: int | None = None) -> np.ndarray:
    """0..1 per pixel: 1 where nearly every neighbour step of the luma is under FLAT_STEP codes (a flat or
    codec-flattened area), 0 on grain, noise, texture and edges. codes: (H, W, 3) or (H, W) in 8-bit code units."""
    x = np.asarray(codes, np.float64)
    y = x @ W709 if x.ndim == 3 else x
    h, w = y.shape
    r = radius or mask_radius(w)
    zx = np.ones((h, w), np.float64)
    zy = np.ones((h, w), np.float64)
    zx[:, :-1] = np.abs(np.diff(y, axis=1)) < FLAT_STEP
    zy[:-1, :] = np.abs(np.diff(y, axis=0)) < FLAT_STEP
    z = 0.5 * (zx + zy)
    k = 2 * r + 1
    f = cv2.blur(z, (k, k), borderType=cv2.BORDER_REFLECT)
    m = np.clip((f - frac) / (1.0 - frac) * 2.0, 0.0, 1.0)
    return cv2.GaussianBlur(m, (0, 0), r / 2.0, borderType=cv2.BORDER_REFLECT)


def deband_flat(codes: np.ndarray, tau_flat: float, frac: float, radius: int | None = None,
                tau: float = TAU) -> np.ndarray:
    """Step 15's deband with a per-pixel threshold t = tau + (tau_flat - tau) * flat. tau_flat == tau: Step 15's
    cl.deband exactly (the same array operations, so bit for bit)."""
    x = np.asarray(codes, np.float64)
    r = radius or cl.deband_radius(x.shape[1])
    if tau_flat == tau:
        return cl.deband(x, tau, r)
    if tau <= 0 and tau_flat <= 0:
        return x
    t = tau + (tau_flat - tau) * flat_mask(x, frac)
    t = t[..., None] if x.ndim == 3 else t
    k = 2 * r + 1
    m = cv2.blur(x, (k, k), borderType=cv2.BORDER_REFLECT)
    d = m - x
    w = np.clip(1.0 - np.abs(d) / np.maximum(t, 1e-9), 0.0, 1.0) ** 2
    return x + d * w


def clean(codes: np.ndarray, *, bits: int, lossy: bool, tau_flat: float, frac: float, scope: str,
          temporal: cl.Temporal | None = None, width_for_radius: int | None = None) -> np.ndarray:
    """The SDR pass of the setting: codes (H, W, 3) float 0..255 -> float 0..255.
    scope '8bit': only an 8-bit source is touched (today's rule); 'all': every source. The temporal denoise stays
    Step 15's: lossy 8-bit video only."""
    x = np.asarray(codes, np.float64)
    if bits == 8 or scope == "all":
        wr = width_for_radius or x.shape[1]
        x = deband_flat(x, tau_flat, frac, cl.deband_radius(wr))
    if bits == 8 and lossy and temporal is not None:
        x = temporal(x)
    return np.clip(x, 0.0, 255.0)


# ------------------------------------------------------------------------------------------------ the HDR arm
def deband_pq(pq01: np.ndarray, flat: np.ndarray, tau_pq_flat: float, radius: int) -> np.ndarray:
    """After the model: the flat-masked deband on PQ code planes (0..1), threshold in 10-bit PQ codes, acting only
    where the SDR was flat (t = tau_pq_flat * flat; no base deband elsewhere). flat from flat_mask on the SDR."""
    if tau_pq_flat <= 0:
        return pq01
    x = np.asarray(pq01, np.float64) * 1023.0
    t = (tau_pq_flat * flat)[..., None]
    k = 2 * radius + 1
    m = cv2.blur(x, (k, k), borderType=cv2.BORDER_REFLECT)
    d = m - x
    w = np.where(t > 1e-9, np.clip(1.0 - np.abs(d) / np.maximum(t, 1e-9), 0.0, 1.0) ** 2, 0.0)
    return np.clip((x + d * w) / 1023.0, 0.0, 1.0)


def pq_decode(e: np.ndarray) -> np.ndarray:
    m1, m2, c1, c2, c3 = 2610 / 16384, 2523 / 32, 3424 / 4096, 2413 / 128, 2392 / 128
    p = np.clip(np.asarray(e, np.float64), 0, 1) ** (1 / m2)
    return 10000.0 * (np.maximum(p - c1, 0) / (c2 - c3 * p)) ** (1 / m1)


def master_after(master_nits: np.ndarray, sdr_codes: np.ndarray, tau_pq_flat: float, frac: float) -> np.ndarray:
    """The 'after' placement: master (BT.2020 nits) -> PQ -> flat-masked deband -> nits."""
    flat = flat_mask(sdr_codes, frac)
    if flat.shape != master_nits.shape[:2]:
        flat = cv2.resize(flat, (master_nits.shape[1], master_nits.shape[0]), interpolation=cv2.INTER_LINEAR)
    e = cl.pq_encode(master_nits)
    return pq_decode(deband_pq(e, flat, tau_pq_flat, cl.deband_radius(master_nits.shape[1])))


# ------------------------------------------------------------------------------------------------ measures
def pq_y_float(master2020_nits: np.ndarray) -> np.ndarray:
    """The master's PQ Y' (BT.2020 NCL) in 10-bit full-range units, float: no rounding, no dither."""
    return (cl.pq_encode(master2020_nits) @ np.array([0.2627, 0.6780, 0.0593])) * 1023.0


def flat_block_grid(y: np.ndarray, flat: np.ndarray, thresh: float = 0.5) -> float:
    """core/block_grid's ratio (mean step across 8x8 block edges over the mean step elsewhere) counted only where
    the flat mask is above `thresh`: the block edges inside bands. 1 = no grid; NaN when too few flat pixels."""
    L = np.asarray(y, np.float64)
    h, w = L.shape
    if w < 16 or h < 16:
        return float("nan")
    F = flat > thresh
    dx, dy = np.abs(np.diff(L, axis=1)), np.abs(np.diff(L, axis=0))
    fx, fy = F[:, 1:] & F[:, :-1], F[1:, :] & F[:-1, :]
    ex = np.broadcast_to(((np.arange(w - 1) & 7) == 7)[None, :], dx.shape)
    ey = np.broadcast_to(((np.arange(h - 1) & 7) == 7)[:, None], dy.shape)
    e_s = dx[fx & ex].sum() + dy[fy & ey].sum()
    e_n = int((fx & ex).sum() + (fy & ey).sum())
    o_s = dx[fx & ~ex].sum() + dy[fy & ~ey].sum()
    o_n = int((fx & ~ex).sum() + (fy & ~ey).sum())
    if e_n < 1000 or o_n < 1000:
        return float("nan")
    o = o_s / o_n
    return float(e_s / e_n / o) if o > 1e-12 else float("nan")
