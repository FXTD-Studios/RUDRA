"""Step 26d Experiment 2: region evidence along one coherent second motion, on synthetic shots with a known answer.

  - grain only, an opaque mover: no evidence
  - a transparent layer moving unlike the background inside a pane: evidence inside, none outside
  - a 'crowd' (many small opaque patches, each moving its own way and turning every frame): no evidence,
    the case per-pixel evidence (Experiment 1) got wrong
"""
import sys
from pathlib import Path

import cv2
import numpy as np
import pytest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO / "tests"))
lc = pytest.importorskip("step26d.layer_coherence", reason="needs tools/step16_curves (the app's read)")
import test_step26d_motion_confidence as t1  # noqa: E402

W, H, N, D = t1.W, t1.H, t1.N, 3


def crowd(seed=7):
    bgw = t1.texture(seed, W + 80, H + 40)
    g = np.random.default_rng(seed)
    people = [(g.uniform(80, W - 40), g.uniform(60, H - 40), t1.texture(seed + 10 + i, 14, 22, 1.0, 0.1, 0.9)) for i in range(40)]
    codes = []
    pos = [[x, y] for x, y, _ in people]
    for i in range(N):
        bg = bgw[20:20 + H, 40 + i:40 + i + W].copy()
        for p, (_, _, tex) in zip(pos, people):
            p[0] += g.normal(0, 3)
            p[1] += g.normal(0, 3)
            x, y = int(np.clip(p[0], 0, W - 14)), int(np.clip(p[1], 0, H - 22))
            bg[y:y + 22, x:x + 14] = np.roll(tex, int(g.integers(-3, 4)), axis=0)   # limbs: the patch changes too
        c = t1.mc.gc.to_sdr(np.repeat(bg[..., None], 3, -1)).astype(np.float32) + g.normal(0, 1.0, (H, W, 3))
        codes.append(np.clip(np.round(c), 0, 255).astype(np.uint8))
    return codes


def conf2(codes):
    sh = t1.mc.Shot(codes)
    sh.calibrate(list(range(sh.n)))
    A = lc.frames_analysis(sh, range(sh.n))
    return [lc.confidence2(sh, A, t, None, (H, W))[0] for t in range(D, N - D)]   # both gaps (1 and 3)


def masks(pane):
    inner = np.zeros_like(pane, bool)
    inner[H // 4 + 8: 3 * H // 4 - 8, W // 4 + 8: 3 * W // 4 - 8] = True
    return inner, cv2.dilate(pane, np.ones((15, 15), np.uint8)) == 0


def test_grain_and_an_opaque_mover_have_no_evidence():
    for kw in ({}, {"mover": True}):
        C = np.stack(conf2(t1.shot(**kw)[0]))
        assert (C > 0.5).mean() < 0.01, kw


def test_a_transparent_layer_is_found_inside_the_pane_only():
    codes, pane = t1.shot(layer=True)
    C = np.stack(conf2(codes))
    inner, outer = masks(pane)
    # Pooled evidence is conservative: a mean of about 0.28 inside on this small frame, against 0 for every negative
    # (Experiment 1's per-pixel map read 0.73 here, but also took a crowd for a layer on real footage).
    assert C[:, inner].mean() > 0.15
    assert (C[:, inner] > 0.5).mean() > 0.1
    assert (C[:, outer] > 0.5).mean() < 0.01


def test_more_grain_still_has_no_evidence():
    C = np.stack(conf2(t1.shot(grain=3.0, seed=5)[0]))
    assert (C > 0.5).mean() < 0.01


def test_a_crowd_is_not_a_layer():
    C = np.stack(conf2(crowd()))
    assert (C > 0.5).mean() < 0.01
