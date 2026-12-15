#!/usr/bin/env python3
"""1.5 Step 28: frame stacking (configs/experiments/step28_frame_stacking_1_5.json). The reference.

Frame t's neighbours t-K..t+K are aligned onto it (DIS optical flow, forward-backward checked), weighted by how
well they agree with it, and averaged with it; the result is clipped to the source's own quantisation interval
(x_t +- half a source code), so re-rounding it gives the decoded source back. Codes are float 8-bit units (0..255)
whatever the source depth. Deterministic (OpenCV on one thread).
"""
from __future__ import annotations

import numpy as np
import cv2

W709 = np.array([0.2126, 0.7152, 0.0722])
FB_PX = 1.0           # forward-backward error under which a flow vector counts as valid
MOTION_PX = 2.0       # flow magnitude above which a pixel counts as moving (the motion guard)

cv2.setNumThreads(1)


def luma8(codes: np.ndarray) -> np.ndarray:
    return np.clip(np.rint(np.asarray(codes, np.float64) @ W709), 0, 255).astype(np.uint8)


def half_code(bits: int) -> float:
    """Half a source code in 8-bit units: 0.5 for 8-bit, 0.5 * 255 / 1023 for 10-bit, ..."""
    return 0.5 * 255.0 / ((1 << int(bits)) - 1)


class Flow:
    """DIS optical flow, preset MEDIUM, as registered. flow(a, b)[y, x] = where pixel (x, y) of a is found in b."""

    def __init__(self):
        self.dis = cv2.DISOpticalFlow_create(cv2.DISOPTICAL_FLOW_PRESET_MEDIUM)

    def __call__(self, a8: np.ndarray, b8: np.ndarray) -> np.ndarray:
        return self.dis.calc(a8, b8, None)


def _grid(h, w):
    gx, gy = np.meshgrid(np.arange(w, dtype=np.float32), np.arange(h, dtype=np.float32))
    return gx, gy


def warp_onto(nb: np.ndarray, f_tn: np.ndarray, f_nt: np.ndarray):
    """The neighbour warped onto t, and where that warp is valid (inside, forward-backward < FB_PX)."""
    h, w = f_tn.shape[:2]
    gx, gy = _grid(h, w)
    mx, my = gx + f_tn[..., 0], gy + f_tn[..., 1]
    warped = cv2.remap(np.asarray(nb, np.float32), mx, my, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
    back = cv2.remap(f_nt, mx, my, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
    fb = np.hypot(f_tn[..., 0] + back[..., 0], f_tn[..., 1] + back[..., 1])
    inside = (mx >= 0) & (mx <= w - 1) & (my >= 0) & (my <= h - 1)
    return warped.astype(np.float64), inside & (fb < FB_PX)


def stack(frames: list[np.ndarray], t: int, K: int, sigma: float, bits: int,
          flow: Flow | None = None, lumas: list[np.ndarray] | None = None, info: dict | None = None,
          cache: dict | None = None) -> np.ndarray:
    """Frame t of `frames` ((H, W, 3) float codes 0..255) stacked with up to K neighbours on each side.
    K = 0: frame t unchanged (the same array). `info`, if given, gets 'motion' (bool map) and 'used' (neighbours)."""
    x = frames[t]
    if K <= 0:
        return x
    flow = flow or Flow()
    lumas = lumas or [None] * len(frames)
    if lumas[t] is None:
        lumas[t] = luma8(frames[t])
    xt = np.asarray(x, np.float64)
    num, den = xt.copy(), np.ones(xt.shape[:2])
    moving = np.zeros(xt.shape[:2], np.int32)
    invalid = np.zeros(xt.shape[:2], np.int32)
    nearest_mag, nearest_dist, used = None, None, 0
    for n in range(max(0, t - K), min(len(frames), t + K + 1)):
        if n == t:
            continue
        if lumas[n] is None:
            lumas[n] = luma8(frames[n])
        if cache is not None and (t, n) in cache:
            f_tn, f_nt = cache[(t, n)]
        else:
            f_tn, f_nt = flow(lumas[t], lumas[n]), flow(lumas[n], lumas[t])
            if cache is not None:
                cache[(t, n)] = (f_tn, f_nt)
        warped, valid = warp_onto(frames[n], f_tn, f_nt)
        d = cv2.blur(np.abs(warped - xt).mean(axis=2), (3, 3), borderType=cv2.BORDER_REFLECT)
        w = valid * np.exp(-(d / sigma) ** 2)
        num += warped * w[..., None]
        den += w
        used += 1
        invalid += ~valid
        if nearest_dist is None or abs(n - t) < nearest_dist:
            nearest_dist, nearest_mag = abs(n - t), np.hypot(f_tn[..., 0], f_tn[..., 1])
    y = num / den[..., None]
    hc = half_code(bits) * (1.0 - 1e-6)   # just inside the cell: exactly half a code away could round either way
    y = np.clip(y, xt - hc, xt + hc)
    if info is not None:
        info["used"] = used
        info["motion"] = (nearest_mag > MOTION_PX) | (invalid * 2 > used) if used else np.zeros(xt.shape[:2], bool)
    return np.clip(y, 0.0, 255.0)


def round_trip_share(y: np.ndarray, x: np.ndarray, bits: int) -> float:
    """Share of samples that stay inside the decoded value's own cell (|y - x| < half a source code). For a source
    on the code grid (stills, PNG) that is exactly 're-rounds to the same code'; a YUV video decoded to RGB is not on
    the RGB grid, so the cell is centred on the decoded value."""
    return float((np.abs(np.asarray(y, np.float64) - np.asarray(x, np.float64)) < half_code(bits)).mean())
