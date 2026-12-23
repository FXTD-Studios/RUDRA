import numpy as np

from tools.h0.ictcp_dev import b9_pq, correct, ictcp, move, pq_to_nits
from tools.h0.spatial_dev import spatial


def test_spatial_keeps_flat_fields_zeros_and_signs():
    field = np.full((27, 32), 1.5)
    np.testing.assert_allclose(spatial(field), field, atol=1e-12, rtol=0.)
    field[:, :15] = -.75
    field[0:4, :] = 0
    out = spatial(field)
    np.testing.assert_array_equal(np.sign(out), np.sign(field))
    assert 0 < out[16, 15] < out[16, 24]
    np.testing.assert_allclose(out[16, 5], -.75, atol=1e-12, rtol=0.)


def test_shift_preserves_chroma_and_bounds_before_rounding():
    rgb = np.array([[350., 80., 120.], [750., 950., 120.], [100., 0., 300.],
                    [600., 500., 420.], [80., 60., 180.]])
    out = move(rgb, np.array([.5, 2., -1., -1., 0.]))
    assert out.min() >= 0 and out.max() <= 1000
    assert out[0, 0] > rgb[0, 0] and out[3, 0] < rgb[3, 0]
    assert 999 <= out[1].max() <= 1000
    np.testing.assert_array_equal(out[-1], rgb[-1])
    np.testing.assert_allclose(ictcp(out)[:, 1:], ictcp(rgb)[:, 1:], rtol=0., atol=1e-9)


def test_knee_peak_fallback_and_pq_quantization():
    rgb = np.array([[500., 300., 100.], [900., 100., 250.], [1100., 300., 320.], [0., 0., 0.]])
    rgb = pq_to_nits(np.rint(b9_pq(rgb)*65535)/65535)
    c = np.full_like(rgb, 230, dtype=np.uint8)
    c[0] = 165
    for model in ({}, {170: 0., 250: 0.}):
        np.testing.assert_array_equal(correct(rgb, c, model)[0], rgb)
    out, drift = correct(rgb, c, {170: 2., 250: 2.})
    assert drift <= 1e-9
    np.testing.assert_array_equal(out[[0, 2, 3]], rgb[[0, 2, 3]])
    assert rgb[1].max() < out[1].max() <= 1000
    codes = b9_pq(out[1])*65535
    np.testing.assert_allclose(codes, np.rint(codes), rtol=0., atol=1e-7)
