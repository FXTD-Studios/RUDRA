import numpy as np

from tools.h0.edge_audit import edges
from tools.h0.luma_dev import W, correct, gain, knee


def test_slope_and_signed_neutral_order():
    y = np.geomspace(5., 950., 512)
    p = np.repeat(y[:, None], 3, axis=1)
    c = np.full_like(p, 240, dtype=np.uint8)
    for target in (-2., 2.):
        model = {210: target, 240: target}
        stops = gain(p, c, model)
        assert np.max(np.abs(np.diff(stops) / np.diff(np.log2(y)))) <= .6 + 1e-12
        if target > 0:
            old, _ = correct(p, c, model, gain_model=gain)
            assert np.any(np.diff(old @ W) < 0)
        out, _ = correct(p, c, model, gain_model=gain, iterations=24)
        assert np.all(np.diff(out @ W) >= 0)


def test_equal_luminance_knee_and_fallback():
    p = np.array([[190., 190., 190.], [300., 160., 70.]])
    p *= (190 / (p @ W))[:, None]
    c = np.array([[240, 240, 240], [250, 170, 90]], dtype=np.uint8)
    model = {210: 1., 230: 1.}
    a, b = gain(p, c, model)
    assert a > 0 and abs(a - b) < 1e-12
    assert not gain(p, c, {180: 1., 230: 1.}).any()
    c[:] = 165
    np.testing.assert_array_equal(correct(p, c, model, gain_model=gain)[0], p)
    assert abs(knee(np.full(60, 88.), np.full((60, 3), 165)) - 88.) < 1e-12


def test_edges_detect_excess_and_reversal_on_both_axes():
    t = np.repeat(np.array([[250., 500.], [500., 250.]])[:, :, None], 3, axis=2)
    c = np.full_like(t, 185, dtype=np.uint8)
    q = np.where(t == 250., 800., 100.)
    r = edges(t, t, c, {"candidate": q})["candidate"]
    assert r["counts"]["vertical"] == r["counts"]["horizontal"] == 2
    assert r["counts"]["reversal"] == r["counts"]["excess"] == 4
    assert r["signed"] < 0 and r["magnitude"] > 0
