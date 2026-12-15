import numpy as np

from tools.h0.family_dev import correct, fit, sample
from tools.h0.coverage_dev import partition


def test_coverage_guards_are_exclusive_and_fallback_takes_precedence():
    p = np.array([[200., 200., 200.], [200., 100., 100.]] * 2)
    c = np.array([[165]*3]*2 + [[220]*3]*2, dtype=np.uint8)
    t = np.full_like(p, 300.)
    counts = partition(p, c, t, {170: 1, 220: 1})
    assert counts == dict(support=4, code=1, both=1, active=1, spread=1, other=0)
    assert partition(p, c, t, {}) == dict(support=4, fallback=4)


def test_held_out_title_and_other_families_are_excluded():
    samples = {f"{i:02d}_real_trim": {170: v, 190: v} for i, v in enumerate([9, 9, 1, 2, 3])}
    samples["03_agx"] = {170: 9}
    assert fit(samples, ["a", "a", "b", "b", "c"], "00_real_trim") == {170: 2, 190: 2}
    assert not fit(samples, ["a", "a", "b", "b", "c"], "00_unknown")


def test_shoulder_preserves_dark_and_saturated_pixels_and_caps_peak():
    p = np.array([[10., 10., 10.], [500., 100., 50.], [300., 300., 300.]])
    c = np.array([[165]*3, [225]*3, [220]*3], dtype=np.uint8)
    assert correct(p, c, {170: 3}) is p
    q = correct(p, c, {170: 3, 220: 3})
    np.testing.assert_array_equal(q[:2], p[:2])
    np.testing.assert_allclose(q[2], 1000.)


def test_knots_require_support_excluding_clip():
    p = np.ones((50, 3))
    c = np.full_like(p, 245, dtype=np.uint8)
    assert sample(p, 2*p, c)[250] == 1
    c[-1] = 250
    assert not sample(p, 2*p, c)
