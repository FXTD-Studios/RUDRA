"""Synthetic controls only, independent of all video corpora and the native runtime."""
import math

import numpy as np
import pytest

from tools.h0.metrics import picture, pu21_encode
from tools.h0.temporal import clipped_control, lag_check


def test_pu21_absolute_scalar_ramp():
    def scalar(n):
        l = math.pow(max(.005, min(n, 10000.)), .9062562627)
        v = (.353487901 + .3734658629*l) / (1. + .00008277049286*l)
        return 596.3148142 * (math.pow(v, .09150303166) - .9099517204)
    r = np.array([0., .005, .01, .1, 1., 10., 203., 1000., 10000., 16000.])
    np.testing.assert_allclose(pu21_encode(r), [scalar(x) for x in r], rtol=0, atol=1e-8)


def test_shot_constant_gain_does_not_hide_pumping_or_drop_frames():
    t = np.ones((3, 12, 12, 3))
    c = np.full(t.shape, 88, np.uint8)
    r = picture(t*2, t, c)
    assert r["gain_ev"] == -1 and r["aligned_pu"]["0"]["exact_pu_match"]
    assert r["raw_pu"]["-3"]["floor_fraction_out_ref"] == [0, 0]
    p = t.copy()
    p[1] *= 2
    r = picture(p, t, c)
    assert r["gain_ev"] == 0 and r["frames"] == 3
    assert math.isfinite(r["aligned_pu"]["0"]["db"])
    assert picture(p, t, c*0)["aligned_pu"] is None
    with pytest.raises(ValueError):
        picture(p[1:], t, c)


def test_contrast_hue_clipping_and_hdr_bands():
    t = np.full((1, 16, 24, 3), [480., 350., 300.])
    t[:, :, 1::2] *= 2
    c = np.full(t.shape, 211, np.uint8)
    c[:, :4, :, 0] = 255
    clean = picture(t, t, c)
    assert clean["primary"]["pixels"] == 12*24
    assert clean["bands"]["203_to_400"]["1"]["pixels"] == 48
    assert clean["bands"]["400_to_1000"]["0"]["pixels"] == 144
    assert clean["bands"]["above_1000"]["3"]["mae_median"] is None
    assert clean["median_colour_only_de_itp"] == 0
    flat = picture(np.broadcast_to(t.mean(axis=2, keepdims=True), t.shape), t, c)
    assert flat["contrast_error_p95_stops"] == pytest.approx(1.)
    shifted = picture(t[..., ::-1], t, c)
    assert shifted["median_itp_hue_degrees"] > 0 and shifted["median_colour_only_de_itp"] > 0


@pytest.mark.parametrize("step,expected", [(.08, "PASS"), (.15, "FAIL")])
def test_static_same_mask_and_limit(step, expected):
    t = np.full((16, 12, 12, 3), 600.)
    c = np.full(t.shape, 250, np.uint8)
    c[::2] += 2
    p = t.copy()
    p[::2] *= 2**step
    r = clipped_control(p, t, c)
    assert r["static_verdict"] == expected and r["static_pixels"] == 15*144
    assert clipped_control(p, t, c, cuts=range(1, 6))["static_verdict"] == "NOT_MEASURED"
    assert clipped_control(p, t, c-5)["static_verdict"] == "NOT_MEASURED"
    p[1] = 0
    assert clipped_control(p, t, c)["static_verdict"] == "INVALID"


def test_scene_change_is_not_a_static_pass_or_a_flicker_excuse():
    t = np.full((24, 12, 12, 3), 350.)
    t[::2] *= 2
    c = np.full(t.shape, 255, np.uint8)
    good = clipped_control(t, t, c)
    assert good["static_verdict"] == "NOT_MEASURED"
    assert good["dynamic"]["error_p95"] < 1e-5
    p = t.copy()
    p[::3] *= 2**.15
    assert clipped_control(p, t, c)["dynamic"]["error_p95"] > .14
    assert clipped_control(t*0+350., t, c)["dynamic"]["signed_gain"] == 0


@pytest.mark.parametrize("delay", [1, 2, 3, 6])
def test_injected_lag(delay):
    x = np.r_[np.zeros(24), np.ones(216)]
    y = np.roll(x, delay)
    y[:delay] = 0
    r = lag_check(x, y, 24, 1)
    assert r == {"added_frames": delay, "verdict": "PASS" if delay <= 2 else "FAIL"}
    assert lag_check(x, y*.97, 24, 1)["verdict"] == "INCONCLUSIVE"


def test_integrity_refuses_silent_omissions_and_duplicate_keys():
    from tools.h0.audit import index, inspect_row, SHA, PREFIX, BANDS
    r = {"clip": "a", "frames": 48, "qa": {
        "tool": {"config_sha256": SHA},
        "frames": [{"frame_number": i, "index": i} for i in range(48)],
        "checks": [{"id": PREFIX + b, "limit": .10, "value": .1, "verdict": "PASS"} for b in BANDS]}}
    assert inspect_row(r)["shadows"]["verdict"] == "PASS"
    for rows in ([r, r], [], [dict(r, error="missing")]):
        with pytest.raises(ValueError):
            index(rows, {"a"})
    r["qa"]["checks"][-1]["value"] = .101
    with pytest.raises(ValueError):
        inspect_row(r)
    r["qa"]["checks"].pop()
    with pytest.raises(ValueError):
        inspect_row(r)
    r["qa"]["frames"].pop()
    with pytest.raises(ValueError):
        inspect_row(r)


def test_selector_requires_distinct_shots_and_support():
    from tools.h0.picker import choose
    x = np.ones((9, 3))
    errors = np.tile([.5, .2], (9, 1))
    assert choose(x[0], x, errors, np.arange(9)) == 1
    assert choose(x[0], x, errors, np.zeros(9)) == 0
    assert choose(x[0]*4, x, errors, np.arange(9)) == 0
    errors[6:, 1] = .5
    assert choose(x[0], x, errors, np.arange(9)) == 0


def test_highlight_only_preserves_knee_and_limits_peak():
    from tools.h0.highlight_only import blend
    c = np.array([[[165, 165, 165], [231, 222, 211], [255, 255, 255]]], np.uint8)
    p = np.array([[[180., 170., 110.], [700., 500., 400.], [0., 0., 0.]]])
    result = blend(p, 4*p, c)
    np.testing.assert_array_equal(result[:, 0], p[:, 0])
    np.testing.assert_array_equal(result[:, 2], p[:, 2])
    assert result.max() == pytest.approx(1000.)
    np.testing.assert_allclose(result[:, 1]/p[:, 1], 1000/700)


def test_leave_one_out_does_not_use_its_own_best_curve():
    from tools.h0.compare import compare
    names = ["bt1886_shoulder", "agx"]
    r = compare([[1., .9]] * 7 + [[0., 2.]], names, [names[0]] * 8)
    assert r["choices"] == {"bt1886_shoulder": 7, "agx": 1}
    assert r["decision"] == "FAIL"
    assert compare([[1., .9]] * 7, names, [])["decision"] == "INSUFFICIENT_COVERAGE"
