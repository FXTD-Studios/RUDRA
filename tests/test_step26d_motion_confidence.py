"""Step 26d Experiment 1: the confidence map on synthetic shots whose answer is known (no data needed).

  - a textured background panning with grain only: no reflection evidence anywhere
  - an opaque object moving across it: protected (one layer moving), not taken for a reflection
  - a transparent layer moving unlike the background inside a pane: evidence inside the pane, none outside
  - forward-backward error is zero for a consistent pair of flows
"""
import sys
from pathlib import Path

import cv2
import numpy as np
import pytest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
mc = pytest.importorskip("step26d.motion_confidence", reason="needs tools/step16_curves (the app's read)")

W, H, N = 320, 192, 13


def texture(seed, w, h, sigma=2.0, lo=0.05, hi=0.6):
    g = np.random.default_rng(seed)
    a = cv2.GaussianBlur(g.random((h, w)).astype(np.float32), (0, 0), sigma)
    a = (a - a.min()) / (np.ptp(a) + 1e-9)
    return (lo + (hi - lo) * a).astype(np.float32)


def shot(mover=False, layer=False, grain=1.0, seed=1):
    bgw = texture(seed, W + 80, H + 40)
    fg = texture(seed + 1, 40, 40, 1.5, 0.7, 0.9)
    rl = texture(seed + 2, W + 80, H + 40, 3.0, 0.0, 1.0)
    g = np.random.default_rng(seed + 3)
    pane = np.zeros((H, W), np.float32)
    pane[H // 4: 3 * H // 4, W // 4: 3 * W // 4] = 1
    codes = []
    for i in range(N):
        bg = bgw[20:20 + H, 40 + i:40 + i + W].copy()                          # pans 1 px a frame
        if mover:
            x0 = 60 + 4 * i
            bg[70:110, x0:x0 + 40] = fg                                      # an opaque object, 3 px a frame faster
        lin = np.repeat(bg[..., None], 3, -1)
        if layer:
            r = rl[20 - i:20 - i + H, 40 - 3 * i: 40 - 3 * i + W]            # moves the other way, and down
            lin = lin + (0.25 * r * pane)[..., None]
        c = mc.gc.to_sdr(lin).astype(np.float32) + g.normal(0, grain, (H, W, 3))
        codes.append(np.clip(np.round(c), 0, 255).astype(np.uint8))
    return codes, pane


def conf(codes):
    sh = mc.Shot(codes)
    sh.calibrate(list(range(sh.n)))
    return [sh.confidence(t, (H, W))[0] for t in range(2, N - 2)]


def test_grain_only_has_no_evidence():
    C = np.stack(conf(shot()[0]))
    assert C.mean() < 0.02
    assert (C > 0.5).mean() < 0.01


def test_an_opaque_mover_is_protected():
    codes, _ = shot(mover=True)
    C = np.stack(conf(codes))
    assert (C > 0.5).mean() < 0.02


def test_a_transparent_layer_is_found_inside_the_pane_only():
    codes, pane = shot(layer=True)
    C = np.stack(conf(codes))
    inner = np.zeros_like(pane, bool)
    inner[H // 4 + 8: 3 * H // 4 - 8, W // 4 + 8: 3 * W // 4 - 8] = True
    outer = cv2.dilate(pane, np.ones((15, 15), np.uint8)) == 0
    assert C[:, inner].mean() > 0.5
    assert (C[:, outer] > 0.5).mean() < 0.02


def test_forward_backward_error_is_zero_for_consistent_flows():
    F = np.zeros((20, 30, 2), np.float32)
    F[..., 0] = 2.0
    assert np.nanmax(mc.fb_error(F, -F)[:, :25]) < 1e-5
