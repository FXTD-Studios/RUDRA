import numpy as np

from tools.h0.gain_audit import attribute
from tools.h0.reversals import classify
from tools.h0.surface_dev import DIM, SHAPE, check_ramp, gain, normal_matrix, train


def test_reversal_attribution_uses_last_transition_and_tracks_baseline_separately():
    ref = np.ones(5)
    stages = np.array([[-1., 1., -1., 1., -1.],
                       [-1., -1., 1., 1., 1.],
                       [-1., -1., -1., 1., 1.],
                       [-1., -1., -1., -1., 3.]])
    counts, p95 = classify(ref, stages)
    assert p95 == 2.
    assert counts["continuous"] == counts["requested"] == counts["projected"] == counts["encoded"] == 1
    assert counts["baseline"] == 2 and counts["resolved"] == 1 and counts["reversal"] == 4


def test_attribute_guard_and_projection_on_identical_edges():
    a = np.zeros((2, 2))
    b = np.array([[0., 1.], [1., 0.]])
    row = attribute(a == 0, [a, a, b, b*.75, b*.5, b*.5])
    assert row["mean"] == dict(slope=1., guard=-.25, projection=-.25, rounding=0.)
    assert row["net"] == .5 and row["n"] == 4


def test_bilinear_gain_and_anchor():
    grid = np.arange(1., 6.)[:, None]*.2 + np.arange(8.)[None, :]*.05
    check_ramp(grid)
    p = np.full((4, 3), 2**4.5)
    c = np.repeat(np.array([0, 165, 175, 195], dtype=np.uint8)[:, None], 3, axis=1)
    np.testing.assert_allclose(gain(p, c, grid), [0., 0., .1375, .375])


def test_gram_matches_pixel_and_two_direction_gradient_loss():
    p = np.full((2, 2, 3), 80.)
    c = np.repeat(np.array([[165, 200], [215, 230]])[..., None], 3, axis=-1)
    t = 2*p
    grid = np.arange(DIM).reshape(SHAPE)/DIM
    coeff = np.r_[grid.ravel(), -1.]
    error = gain(p, c, grid) - 1
    expected = np.sum(error[c[..., 0] > 165]**2) + 16*sum(np.sum(np.diff(error, axis=i)**2) for i in (0, 1))
    np.testing.assert_allclose(coeff @ normal_matrix(p, t, c) @ coeff, expected / 256)


def test_no_title_or_family_leakage():
    a = np.eye(DIM+1)
    a[:-1, -1] = .5
    data = {"00_real_trim": a, "01_real_trim": a, "02_agx": a, "03_real_trim": a}
    grid, keys = train(data, ["a", "a", "b", "c"], "a", "real_trim")
    assert keys == ["03_real_trim"]
    assert np.min(grid) > 0
    assert not train(data, ["a", "a", "b", "c"], "a", "unknown")[0]
