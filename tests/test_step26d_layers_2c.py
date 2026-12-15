"""Step 26d Experiment 2c: two-layer separation along two motions, on synthetic shots with a known answer.

  - a transparent layer moving unlike the background inside a pane: its motion is found, and the output is closer
    to the true background inside the pane, untouched outside
  - grain, more grain, an opaque mover, a crowd: almost nothing is changed
"""
import sys
from pathlib import Path

import numpy as np
import pytest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO / "tests"))
L2 = pytest.importorskip("step26d.layers_2c", reason="needs tools/step16_curves (the app's read)")
import test_step26d_layer_coherence as t2  # noqa: E402
import test_step26d_motion_confidence as t1  # noqa: E402

H, W, N, D = t1.H, t1.W, t1.N, 3


def run(codes, ver="v2"):
    sh = t1.mc.Shot(codes)
    sh.calibrate(list(range(sh.n)))
    A = {t: L2.lc.analyse(sh, t) for t in range(sh.n)}
    pool = {t: L2.tiles_at(sh, A, t, ver) for t in range(D, N - D)}
    return [L2.frame_2c(sh, A, t, ver, (H, W), pool) for t in range(D, N - D)]


def test_a_transparent_layer_is_separated_inside_the_pane_only():
    codes, pane = t1.shot(layer=True)
    bgw = t1.texture(1, W + 80, H + 40)
    inner, outer = t2.masks(pane)
    P = pane > 0.5
    em, eo = [], []
    for t, (f, wf, info) in zip(range(D, N - D), run(codes)):
        assert f is not None
        # true motion against the background: +4, +1 px a frame at full size, (2, 0.5) at half size
        assert abs(info["v"][0] - 2.0) < 0.4 and abs(info["v"][1] - 0.5) < 0.4
        m = t1.mc.b.lin_of(codes[t])
        o = f(m)
        yt = np.log2(L2.lc.lum(np.repeat(bgw[20:20 + H, 40 + t:40 + t + W][..., None], 3, -1))[P])
        em.append(np.abs(np.log2(L2.lc.lum(m)[P]) - yt).mean())
        eo.append(np.abs(np.log2(L2.lc.lum(o)[P]) - yt).mean())
        assert (wf[outer] > 0.5).mean() < 0.01
    assert np.mean(eo) < 0.7 * np.mean(em)


@pytest.mark.parametrize("case", ["grain", "mover", "more_grain", "crowd"])
def test_negatives_are_left_alone(case):
    codes = {"grain": lambda: t1.shot()[0], "mover": lambda: t1.shot(mover=True)[0],
             "more_grain": lambda: t1.shot(grain=3.0, seed=5)[0], "crowd": t2.crowd}[case]()
    assert np.mean([(wf > 0.5).mean() for _, wf, _ in run(codes)]) < 0.01
