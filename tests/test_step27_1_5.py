"""1.5 Step 27: flat skies (tools/step27_flat_skies.py)."""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))

import step15_clean as cl  # noqa: E402
import step27_flat_skies as fs  # noqa: E402


def _blocks(step=2.5, h=272, w=480, noise_cols=120, seed=2):
    """A smooth diagonal sky flattened to 8x8 blocks (whole codes, `step` per block along the diagonal), with a
    grain patch on the left (sigma 1.5 codes) and a 40-code edge at the bottom right."""
    by, bx = np.mgrid[0:h // 8, 0:w // 8]
    b = np.rint(40 + step * 0.5 * (bx + by))
    y = np.repeat(np.repeat(b, 8, 0), 8, 1).astype(np.float64)
    rng = np.random.default_rng(seed)
    y[:, :noise_cols] = np.rint(y[:, :noise_cols] + rng.normal(0, 1.5, (h, noise_cols)))
    y[h // 2:, w - 100:] += 40
    return np.repeat(y[..., None], 3, axis=2)


SKY = (slice(16, 120), slice(160, 360))


def _steps(c):
    d = np.abs(np.diff(c[SKY][..., 1], axis=1))
    return float(np.percentile(d[d > 0.05], 90)) if (d > 0.05).any() else 0.0


def test_tau_flat_equal_tau_is_step15_bit_for_bit():
    c = _blocks()
    assert np.array_equal(fs.deband_flat(c, fs.TAU, 0.7, 8), cl.deband(c, fs.TAU, 8))
    out = fs.clean(c, bits=8, lossy=False, tau_flat=fs.TAU, frac=0.7, scope="8bit")
    assert np.array_equal(out, cl.clean(c, lossy=False, tau=fs.TAU, scope="all8bit"))


def test_flat_mask_finds_blocks_not_grain():
    c = _blocks()
    m = fs.flat_mask(c, 0.7, 4)
    assert m[SKY].mean() > 0.9
    assert m[16:-16, 16:100].mean() < 0.05


def test_flat_deband_lowers_block_steps_where_step15_cannot():
    c = _blocks(step=2.5)
    s0, s15 = _steps(c), _steps(cl.deband(c, 1.5, 8))
    s27 = _steps(fs.deband_flat(c, 3.0, 0.7, 8))
    assert s0 >= 2.0
    assert s27 < s15 - 0.2


def test_grain_and_edges_see_only_step15():
    c = _blocks()
    a, b = cl.deband(c, 1.5, 8), fs.deband_flat(c, 3.0, 0.7, 8)
    grain = (slice(16, -16), slice(16, 100))
    assert np.abs(a[grain] - b[grain]).max() < 0.05
    edge = slice(200, 260)
    assert abs((b[edge, 420] - b[edge, 340]).mean() - (c[edge, 420] - c[edge, 340]).mean()) < 1.0


def test_scope_8bit_leaves_a_deep_source_alone():
    c = _blocks() / 1.0 + 0.25
    assert np.array_equal(fs.clean(c, bits=16, lossy=True, tau_flat=3.0, frac=0.7, scope="8bit"), np.clip(c, 0, 255))
    assert not np.array_equal(fs.clean(c, bits=16, lossy=True, tau_flat=3.0, frac=0.7, scope="all"), c)


def test_pq_arm_zero_and_unflat_are_identity():
    e = np.random.default_rng(0).uniform(0.1, 0.6, (64, 96, 3))
    assert fs.deband_pq(e, np.ones((64, 96)), 0.0, 4) is e
    assert np.allclose(fs.deband_pq(e, np.zeros((64, 96)), 6.0, 4), e)


def test_pq_roundtrip():
    n = np.array([0.0, 0.1, 1.0, 100.0, 1000.0, 4000.0])
    assert np.allclose(fs.pq_decode(cl.pq_encode(n)), n, rtol=1e-6, atol=1e-6)


def test_flat_block_grid_sees_the_blocks_and_their_removal():
    c = _blocks()
    y = c[..., 1]
    m = fs.flat_mask(c, 0.7, 4)
    g0 = fs.flat_block_grid(y, m)
    g1 = fs.flat_block_grid(fs.deband_flat(c, 3.0, 0.7, 8)[..., 1], m)
    assert g0 > 3.0 and g1 < g0


def test_same_input_same_output():
    c = _blocks()
    assert np.array_equal(fs.deband_flat(c, 2.25, 0.85, 8), fs.deband_flat(c.copy(), 2.25, 0.85, 8))
