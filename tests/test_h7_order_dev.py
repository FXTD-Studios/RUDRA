import numpy as np
import pytest

from tools.h0.ictcp_dev import W, b9_pq, pq_to_nits
from tools.h0.order_dev import envelope, inherited, partial_order, restore_order, transform
from tools.h0.surface_dev import SHAPE


def test_envelope_matches_independent_floyd_warshall_with_zero_edges():
    y = np.array([[64., 64., 80.], [128., 108., 200.]])
    request = np.array([[0., 1., 1.5], [.75, .1, 0.]])
    dist = np.full((y.size, y.size), np.inf)
    for i, j in np.ndindex(dist.shape):
        a, b = np.unravel_index(i, y.shape), np.unravel_index(j, y.shape)
        if sum(abs(x-z) for x, z in zip(a, b)) <= 1:
            dist[i, j] = .5*abs(np.log2(y[a]/y[b]))
    for k in range(y.size):
        dist = np.minimum(dist, dist[:, k, None] + dist[None, k, :])
    expected = (dist + request.ravel()).min(axis=1)
    np.testing.assert_allclose(envelope(y, request).ravel(), expected, atol=1e-12, rtol=0.)


def test_propagates_rounding_conflicts_and_protects_ties():
    def grey(values):
        return np.repeat(np.array(values, float)[None, :, None], 3, axis=2)
    p = grey([10, 20, 30, 40, 80, 80, 110, 150])
    q = grey([25, 35, 40, 40, 90, 92, 105, 170])
    fixed, _, passes = restore_order(p, q)
    assert passes == 3
    np.testing.assert_array_equal(fixed, grey([10, 20, 30, 40, 80, 80, 110, 170]))
    fixed, _, _, _ = partial_order(p, q, np.log2((q @ W)/(p @ W)).clip(min=0))
    assert (np.sign(np.diff(fixed @ W)) == np.sign(np.diff(p @ W))).all()
    assert ((fixed @ W) >= (p @ W)).all()


def test_partial_lift_preserves_order_without_discarding_slack():
    p = np.repeat(np.array([[100., 150.]])[..., None], 3, axis=2)
    q = np.full_like(p, 150.)
    fixed, resets, _, drift = partial_order(p, q, np.array([[np.log2(1.5), 0.]]))
    assert 149 < fixed[0, 0, 0] < fixed[0, 1, 0]
    assert resets == 0 and drift <= 1e-9


@pytest.mark.parametrize("partial", [False, True])
def test_chromatic_checker_peak_and_low_support(partial):
    check = np.indices((5, 6)).sum(axis=0) % 2 == 0
    rgb = np.where(check[..., None], [330., 80., 50.], [130., 300., 140.])
    codes = np.where(check[..., None], [245, 190, 105], [200, 220, 180]).astype(np.uint8)
    codes[0, 0] = 165
    rgb[-1, -1] = [1100., 800., 900.]
    p = pq_to_nits(np.rint(b9_pq(rgb)*65535)/65535)
    grid = np.broadcast_to(np.linspace(.1, 2., SHAPE[0])[:, None], SHAPE)
    out, drift, stats = transform(p, codes, grid, partial=partial)
    assert stats["pairs"] == 49
    assert stats["reversed"] == stats["flattened"] == stats["split"] == 0
    assert drift < 1e-9
    np.testing.assert_array_equal(out[0, 0], p[0, 0])
    np.testing.assert_array_equal(out[-1, -1], p[-1, -1])
    assert ((out @ W) > (p @ W)).any()
    quant = b9_pq(out)*65535
    np.testing.assert_allclose(quant, np.rint(quant), atol=1e-7, rtol=0.)
    assert (out.max(-1) <= np.maximum(1000., p.max(-1))).all()


def test_inherited_and_new_edges_counted_separately():
    def grey(values):
        return np.repeat(np.array(values, float)[None, :, None], 3, axis=2)
    p, t, q = grey([500, 400, 600]), grey([300, 400, 500]), grey([700, 600, 550])
    assert inherited(p, t, np.full_like(t, 220), q, 0.) == {"new": 1, "inherited": 1}
