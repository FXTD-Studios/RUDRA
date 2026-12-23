"""1.5 Step 28: frame stacking (tools/step28_stack.py)."""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))

import step28_stack as st  # noqa: E402


def _scene(h=144, w=256, n=9, noise=0.6, drift=0.37, square=False, seed=3):
    """A smooth sky panning by `drift` px per frame (sub-pixel: each frame rounds differently), with per-frame noise,
    rounded to 8 bits. Optionally a bright square moving 4 px per frame. Returns (rounded frames, float references)."""
    rng = np.random.default_rng(seed)
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float64)
    refs, outs = [], []
    for k in range(n):
        g = 60 + 40 * (xx + k * drift) / w + 20 * yy / h
        g = g + 6 * np.sin((xx + k * drift) / 9.0) * np.cos(yy / 11.0)   # texture to lock the flow on
        if square:
            x0 = 40 + 4 * k
            g[50:80, x0:x0 + 30] = 200
        ref = np.repeat(g[..., None], 3, axis=2)
        refs.append(ref)
        outs.append(np.clip(np.rint(ref + rng.normal(0, noise, ref.shape)), 0, 255))
    return outs, refs


def _rms(a, b, m=None):
    d = (a - b)[8:-8, 8:-8]
    if m is not None:
        d = d[m[8:-8, 8:-8]]
    return float(np.sqrt(np.mean(d ** 2)))


def test_k0_is_identity():
    fr, _ = _scene(n=3)
    assert st.stack(fr, 1, 0, 1.0, 8) is fr[1]


def test_stacking_recovers_precision_on_a_panning_sky():
    fr, ref = _scene()
    t = 4
    y = st.stack(fr, t, 4, 1.5, 8)
    assert _rms(y, ref[t]) < 0.8 * _rms(fr[t], ref[t])


def test_output_rerounds_to_the_source():
    fr, _ = _scene()
    y = st.stack(fr, 4, 4, 1.5, 8)
    assert st.round_trip_share(y, fr[4], 8) == 1.0
    deep = [f + 0.1 for f in fr]
    y10 = st.stack(deep, 4, 2, 1.5, 10)
    assert np.abs(y10 - deep[4]).max() <= st.half_code(10) + 1e-9


def test_a_moving_object_does_not_ghost():
    fr, ref = _scene(square=True)
    t = 4
    info = {}
    y = st.stack(fr, t, 4, 1.5, 8, info=info)
    obj = np.zeros(fr[t].shape[:2], bool)
    obj[46:84, 52:96] = True                         # the square at t and its edges
    assert _rms(y, ref[t], obj) <= _rms(fr[t], ref[t], obj) + 0.02
    assert info["used"] == 8


def test_same_input_same_output():
    fr, _ = _scene(n=5)
    assert np.array_equal(st.stack(fr, 2, 2, 0.75, 8), st.stack([f.copy() for f in fr], 2, 2, 0.75, 8))
