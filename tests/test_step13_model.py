"""1.5 Step 13, the small model (tools/step13_model.py): areas, the gain map, the steer, time, the network."""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np
import pytest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))

import step13_model as sm  # noqa: E402
import step10_baselines as s10  # noqa: E402


def _frame(h=270, w=480):
    rng = np.random.default_rng(1)
    c = np.full((h, w, 3), 0.35, np.float32) + rng.normal(0, 0.01, (h, w, 3)).astype(np.float32)
    c[40:60, 50:90] = 1.0                    # a lamp: clipped, small, bright against its surround
    c[150:260, 200:470] = 0.93               # a wall: near-white, large, flat
    c[100:120, 10:20] = 0.80                 # mid-tone: not an area
    return np.clip(c, 0, 1)


def test_areas_find_the_near_white_and_their_context():
    lab, items = sm.areas(_frame())
    assert len(items) == 2
    for i, f, crop in items:
        assert f.shape == (sm.NFEAT,) and np.isfinite(f).all()
        assert crop.shape == (5, sm.CROP, sm.CROP)
        assert crop[3].max() > 0.5                         # the area's own mask is in its picture
    clipped = sorted(f[1] for _, f, _ in items)
    assert clipped[0] == 0.0 and clipped[1] == 1.0         # the wall has no clipped pixel; the lamp is all clipped


def test_below_the_knee_the_master_is_the_shoulders_exactly():
    c = _frame()
    lab, items = sm.areas(c)
    g = sm.gain_map(lab, {i: 2.0 for i, _, _ in items}, c)
    sh = s10.analytic(c, True)
    out = sm.steer(sh, g)
    below = np.rint(c * 255).max(-1) <= sm.KNEE
    assert np.array_equal(out[below], sh[below])
    assert g.max() <= 2.0 + 1e-6 and g.max() > 1.5         # the lamp's interior gets its gain
    assert g.min() >= 0.0


def test_no_gain_is_the_shoulder():
    c = _frame()
    lab, items = sm.areas(c)
    g = sm.gain_map(lab, {i: 0.0 for i, _, _ in items}, c)
    assert np.array_equal(sm.steer(s10.analytic(c, True), g), s10.analytic(c, True))


def test_over_time_the_gain_follows_where_the_picture_holds_still():
    c8 = np.rint(_frame() * 255).astype(np.uint8)
    t = sm.Temporal()
    g1 = t(c8, np.ones(c8.shape[:2], np.float32))
    assert np.allclose(g1, 1.0)
    moved = c8.copy(); moved[:10] = 0
    g2 = t(moved, np.zeros(c8.shape[:2], np.float32))
    assert np.allclose(g2[20:], sm.EMA)                    # still: follows its previous value
    assert np.allclose(g2[:10], 0.0)                       # moved: starts again


def test_the_network_stays_in_the_registered_range_and_is_small():
    torch = pytest.importorskip("torch")
    net = sm.make_net()
    assert sum(p.numel() for p in net.parameters()) < 40000
    z = net(torch.randn(64, 5, sm.CROP, sm.CROP) * 50, torch.randn(64, sm.NFEAT) * 50)
    assert float(z.min()) >= sm.G_LO - 1e-6 and float(z.max()) <= sm.G_HI + 1e-6
    for p in net.parameters():
        torch.nn.init.zeros_(p)
    assert float(net(torch.zeros(1, 5, sm.CROP, sm.CROP), torch.zeros(1, sm.NFEAT)).abs().max()) == 0.0


def test_near_white_scores_need_enough_pixels():
    c = _frame()
    y = np.full(c.shape[:2], 100.0, np.float32)
    assert sm.near_white_pu(y, y, c) == float("inf")
    small = c.copy(); small[150:260, 200:470] = 0.5; small[40:60, 50:90] = 0.5
    small[0:5, 0:5] = 1.0
    assert sm.near_white_pu(y, y, small) is None
