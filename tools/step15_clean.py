#!/usr/bin/env python3
"""1.5 Step 15: clean skies (configs/experiments/step15_clean_skies_1_5.json). The clean-up chain for the study.

The SDR is cleaned in float codes (0..255) before the expansion, and the master is dithered when it is written:
    deblock (lossy only: the app's Clean compression, ffmpeg spp at its own size) -> deband -> temporal denoise (lossy video only) -> curve -> ... -> dither to 10/12 bits
Every stage with strength 0 returns its input unchanged (bit for bit). numpy + OpenCV; deterministic.
"""
from __future__ import annotations

import numpy as np
import cv2


# ------------------------------------------------------------------------------------------------ deblock
# The app's own Reconstruct > Clean compression (native/app/clean_compression.cpp, since 1.3): ffmpeg's spp at
# quality 3, at the smallest qp of {0, 2, 4, 6, 8} that brings the block grid (core/block_grid.cpp) to 1.10 or
# below; measured and applied at the source's own resolution (the codec's 8x8 grid is there).
CLEAN_QPS = (0, 2, 4, 6, 8)
CLEAN_TARGET = 1.10


def block_grid(luma8: np.ndarray) -> float:
    """core/block_grid.cpp: mean step across 8x8 block edges over the mean step elsewhere (1 = no grid)."""
    L = np.asarray(luma8).astype(np.int32)
    h, w = L.shape
    if w < 16 or h < 16:
        return 1.0
    dx = np.abs(np.diff(L, axis=1))
    dy = np.abs(np.diff(L, axis=0))
    ex = (np.arange(w - 1) & 7) == 7
    ey = (np.arange(h - 1) & 7) == 7
    edge = dx[:, ex].sum() + dy[ey, :].sum()
    edge_n = dx[:, ex].size + dy[ey, :].size
    other = dx[:, ~ex].sum() + dy[~ey, :].sum()
    other_n = dx[:, ~ex].size + dy[~ey, :].size
    if not edge_n or not other_n:
        return 1.0
    o = other / other_n
    return float(edge / edge_n / o) if o > 1e-9 else 1.0


def choose_qp(grids: list[float], tried=CLEAN_QPS, target: float = CLEAN_TARGET) -> int:
    """core choose_cleanup_qp: the first strength whose grid is at the target or below; else the strongest."""
    for q, g in zip(tried, grids):
        if g <= target:
            return q
    return tried[-1]


def luma8(rgb8: np.ndarray) -> np.ndarray:
    """ffmpeg's format=gray from RGB (BT.601 limited, as the app's probe reads it)."""
    y = 16.0 + (65.481 * rgb8[..., 0] + 128.553 * rgb8[..., 1] + 24.966 * rgb8[..., 2]) / 255.0
    return np.clip(np.rint(y), 0, 255).astype(np.uint8)


def spp(rgb8: np.ndarray, qp: int) -> np.ndarray:
    """ffmpeg spp=quality=3:qp=<qp> on one RGB frame at its own size (qp 0: the frame unchanged)."""
    if qp <= 0:
        return rgb8
    import subprocess
    h, w = rgb8.shape[:2]
    r = subprocess.run(["ffmpeg", "-hide_banner", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{w}x{h}",
                        "-i", "-", "-vf", f"spp=quality=3:qp={qp},format=rgb24", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
                       input=np.ascontiguousarray(rgb8, np.uint8).tobytes(), capture_output=True, check=True)
    return np.frombuffer(r.stdout, np.uint8).reshape(h, w, 3).copy()


def auto_qp(frames_rgb8: list[np.ndarray]) -> int:
    """The app's choice over a few frames: the mean grid per strength, then the first under the target."""
    grids = [float(np.mean([block_grid(luma8(spp(f, q))) for f in frames_rgb8])) for q in CLEAN_QPS]
    return choose_qp(grids)


# ------------------------------------------------------------------------------------------------ deband
def deband_radius(width: int, r1920: int = 16) -> int:
    return max(2, int(round(r1920 * width / 1920.0)))


def deband(codes: np.ndarray, tau: float, radius: int) -> np.ndarray:
    """gradfun-style: pull each value toward its neighbourhood mean where the two differ by less than tau codes."""
    if tau <= 0:
        return codes
    x = np.asarray(codes, np.float64)
    k = 2 * radius + 1
    m = cv2.blur(x, (k, k), borderType=cv2.BORDER_REFLECT)
    d = m - x
    w = np.clip(1.0 - np.abs(d) / tau, 0.0, 1.0) ** 2
    return x + d * w


# ------------------------------------------------------------------------------------------------ temporal
class Temporal:
    """Light recursive denoise for lossy video: small changes are averaged over time, real changes pass."""

    def __init__(self, s: float, sigma: float = 1.5):
        self.s, self.sigma, self.prev = s, sigma, None

    def reset(self):
        self.prev = None

    def __call__(self, codes: np.ndarray) -> np.ndarray:
        if self.s <= 0:
            return codes
        x = np.asarray(codes, np.float64)
        if self.prev is None or self.prev.shape != x.shape:
            self.prev = x
            return x
        d = np.abs(x - self.prev)
        y = self.prev + (x - self.prev) * (1.0 - self.s * np.exp(-(d / self.sigma) ** 2))
        self.prev = y
        return y


# ------------------------------------------------------------------------------------------------ dither
def _hash_u32(*keys: np.ndarray) -> np.ndarray:
    h = np.uint32(2166136261)
    out = np.full(np.broadcast(*keys).shape, h, np.uint32)
    for k in keys:
        out ^= np.asarray(k, np.uint32)
        out *= np.uint32(16777619)
        out ^= out >> np.uint32(15)
        out *= np.uint32(0x2C1B3C6D)
        out ^= out >> np.uint32(12)
    return out


def tpdf(shape, frame: int, salt: int = 0) -> np.ndarray:
    """Triangular dither in output codes (-1..+1), from a hash of (frame, y, x, channel): same input, same output."""
    idx = np.indices(shape, dtype=np.uint32)
    a = _hash_u32(np.uint32(frame), np.uint32(salt), *idx).astype(np.float64) / 4294967296.0
    b = _hash_u32(np.uint32(frame), np.uint32(salt + 7919), *idx).astype(np.float64) / 4294967296.0
    return a + b - 1.0


def quantise(v01: np.ndarray, bits: int, dither: bool, frame: int = 0) -> np.ndarray:
    """0..1 float -> integer codes at `bits`, with TPDF dither or plain rounding."""
    top = (1 << bits) - 1
    x = np.asarray(v01, np.float64) * top
    if dither:
        x = x + tpdf(x.shape, frame)
    return np.clip(np.rint(x), 0, top).astype(np.uint16)


# ------------------------------------------------------------------------------------------------ the chain
def clean(codes8: np.ndarray, *, lossy: bool, tau: float, scope: str, temporal: Temporal | None = None,
          width_for_radius: int | None = None) -> np.ndarray:
    """After the deblock (spp, at the source's size): codes (H, W, 3) uint8 or float 0..255 -> float codes 0..255,
    debanded and denoised as the registration orders."""
    x = np.asarray(codes8, np.float64)
    if tau > 0 and (scope == "all8bit" or lossy):
        x = deband(x, tau, deband_radius(width_for_radius or x.shape[1]))
    if lossy and temporal is not None:
        x = temporal(x)
    return np.clip(x, 0.0, 255.0)


# ------------------------------------------------------------------------------------------------ PQ for the banding index
def pq_encode(nits):
    m1, m2, c1, c2, c3 = 2610 / 16384, 2523 / 32, 3424 / 4096, 2413 / 128, 2392 / 128
    y = np.clip(np.asarray(nits, np.float64) / 10000.0, 0.0, 1.0) ** m1
    return ((c1 + c2 * y) / (1.0 + c3 * y)) ** m2


def pq_luma10(master2020_nits: np.ndarray, dither: bool, frame: int = 0) -> np.ndarray:
    """The master as a PQ BT.2020 10-bit Y' plane (non-constant luminance), as an HDR10 file carries it."""
    e = pq_encode(master2020_nits)
    y = e @ np.array([0.2627, 0.6780, 0.0593])
    y = 64.0 / 1023.0 + y * (940.0 - 64.0) / 1023.0             # narrow range, as HDR10
    return quantise(y, 10, dither, frame)
