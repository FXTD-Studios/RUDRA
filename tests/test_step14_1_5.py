"""1.5 Step 14: colour kept in highlights (tools/step14_highlight_colour.py)."""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np
import pytest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))

import step10_baselines as s10  # noqa: E402
import step14_highlight_colour as hc  # noqa: E402


def _codes(seed=0, n=20000):
    rng = np.random.default_rng(seed)
    c = rng.random((1, n, 3))
    c[0, : n // 2] = np.clip(c[0, : n // 2] ** 0.3, 0, 1)             # plenty of bright, saturated pixels
    return np.rint(c * 255) / 255


def test_a0_b0_is_todays_shoulder():
    c = _codes()
    assert np.allclose(hc.render(c, 0.0, 0.0), s10.analytic(c.astype(np.float32), True), rtol=2e-6, atol=1e-5)


@pytest.mark.parametrize("a", hc.A_GRID)
@pytest.mark.parametrize("b", hc.B_GRID)
def test_below_the_knee_is_untouched_and_nothing_leaves_p3(a, b):
    c = _codes(1)
    out, sh = hc.render(c, a, b), hc.render(c, 0.0, 0.0)
    bk = hc.below_knee(c)
    assert bk.any() and np.array_equal(out[bk], sh[bk])
    assert hc.outside_p3(out) == 0
    assert np.array_equal(out, hc.render(c, a, b))                     # same input, same output


def test_one_gain_keeps_the_sdr_colour_ratios():
    c = _codes(2)
    disp709 = c ** 2.4
    out709 = (hc.render(c, 1.0, 0.0) / 203.0) @ np.linalg.inv(np.asarray(s10.M709_2020, np.float64)).T
    r1 = disp709 / np.maximum(disp709.max(-1, keepdims=True), 1e-9)
    r2 = out709 / np.maximum(out709.max(-1, keepdims=True), 1e-9)
    assert np.abs(r1 - r2).max() < 1e-5


def test_p3_reach_moves_only_bright_saturated_pixels_and_adds_saturation():
    c = _codes(3)
    a0, ab = hc.render(c, 0.5, 0.0), hc.render(c, 0.5, 0.35)
    moved = np.abs(ab - a0).max(-1) > 1e-9
    m = c.max(-1)
    assert moved.any() and (m[moved] > 200 / 255).all()
    Y0, Y1 = a0 @ hc.W2020, ab @ hc.W2020
    assert np.allclose(Y0, Y1, rtol=1e-9, atol=1e-9)                   # luminance kept
    s0 = np.linalg.norm(a0 - Y0[..., None], axis=-1); s1 = np.linalg.norm(ab - Y1[..., None], axis=-1)
    assert (s1[moved] >= s0[moved] - 1e-9).all()


def test_delta_e_itp_zero_on_itself_and_grows_with_error():
    rng = np.random.default_rng(4)
    x = rng.uniform(1, 1000, (500, 3))
    assert np.allclose(hc.delta_e_itp(x, x), 0)
    assert (hc.delta_e_itp(x * 1.2, x) > hc.delta_e_itp(x * 1.05, x)).all()


def test_gate_refuses_before_freeze(tmp_path, monkeypatch):
    reg = tmp_path / "r.json"; reg.write_text("{}")
    monkeypatch.setattr(hc, "EXP", reg)
    with pytest.raises(SystemExit):
        hc.main(["gate"])


def test_colour_only_delta_e_ignores_intensity():
    rng = np.random.default_rng(5)
    x = rng.uniform(1, 1000, (300, 3))
    g = hc.ictcp(x)
    assert np.allclose(hc.delta_e_itp_colour(x, x), 0)
    assert (hc.delta_e_itp(x * 1.3, x) > hc.delta_e_itp_colour(x * 1.3, x)).all()
