"""Step 26d Experiment 2b: the background-constrained dense registration on synthetic shots with a known answer.

  - a background whose motion no homography fits (a smooth wobble under a pixel, as lens and rolling shutter give):
    the residue the corner homography leaves on edges falls
  - a transparent layer moving unlike the background inside a pane: still found, and its layer image is not absorbed
  - grain, an opaque mover, a crowd: still no evidence
"""
import sys
from pathlib import Path

import cv2
import numpy as np
import pytest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO / "tests"))
r2 = pytest.importorskip("step26d.registration_2b", reason="needs tools/step16_curves (the app's read)")
import test_step26d_layer_coherence as t2  # noqa: E402
import test_step26d_motion_confidence as t1  # noqa: E402

W, H, N, D = t1.W, t1.H, t1.N, 3


def wobbly(seed=11, amp=0.8, grain=1.0):
    """A panning background seen through a slowly changing smooth displacement (amp px): not a homography."""
    bgw = t1.texture(seed, W + 80, H + 40, 1.2)
    g = np.random.default_rng(seed + 3)
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    codes = []
    for i in range(N):
        ph = 0.9 * i
        dx = amp * np.sin(2 * np.pi * xx / 140 + ph) * np.cos(2 * np.pi * yy / 110)
        dy = amp * np.cos(2 * np.pi * xx / 120 - ph) * np.sin(2 * np.pi * yy / 90 + 0.5 * ph)
        bg = cv2.remap(bgw, xx + 40 + i + dx, yy + 20 + dy, cv2.INTER_CUBIC)
        c = t1.mc.gc.to_sdr(np.repeat(bg[..., None], 3, -1)).astype(np.float32) + g.normal(0, grain, (H, W, 3))
        codes.append(np.clip(np.round(c), 0, 255).astype(np.uint8))
    return codes


def run(codes, ver):
    sh = t1.mc.Shot(codes)
    sh.calibrate(list(range(sh.n)))
    A = {t: r2.analyse(sh, t, ver) for t in range(sh.n)}
    C = [r2.lc.confidence2(sh, A, t, None, (H, W))[0] for t in range(D, N - D)]
    return sh, A, np.stack(C)


def edge_residue(sh, A):
    region = np.zeros((sh.h, sh.w), bool)
    region[12:-12, 12:-12] = True
    rr = [r2.residue(A[t]["S"], sh.Yh[t], region) for t in range(D, N - D)]
    return np.mean([r["R90"] for r in rr]), np.mean([r["edge_median"] for r in rr])


def test_the_dense_correction_lowers_the_residue_a_homography_leaves():
    codes = wobbly()
    r0 = edge_residue(*run(codes, "v0")[:2])
    r1 = edge_residue(*run(codes, "v2")[:2])
    print("residue v0", r0, "v2", r1)
    assert r1[0] < 0.7 * r0[0] and r1[1] < 0.7 * r0[1]


def test_a_transparent_layer_is_still_found_and_not_absorbed():
    codes, pane = t1.shot(layer=True)
    inner, outer = t2.masks(pane)
    sh0, A0, C0 = run(codes, "v0")
    sh1, A1, C1 = run(codes, "v2")
    ih = cv2.resize(inner.astype(np.uint8), (sh1.w, sh1.h), interpolation=cv2.INTER_NEAREST) > 0
    s0 = np.mean([A0[t]["S"][ih].mean() for t in range(D, N - D)])
    s1 = np.mean([A1[t]["S"][ih].mean() for t in range(D, N - D)])
    print("C inner v0 %.3f v2 %.3f | S inner v0 %.4f v2 %.4f" % (C0[:, inner].mean(), C1[:, inner].mean(), s0, s1))
    assert s1 > 0.8 * s0
    assert C1[:, inner].mean() > 0.15 and (C1[:, inner] > 0.5).mean() > 0.1
    assert (C1[:, outer] > 0.5).mean() < 0.01


@pytest.mark.parametrize("case", ["grain", "mover", "more_grain", "crowd"])
def test_negatives_still_have_no_evidence(case):
    codes = {"grain": lambda: t1.shot()[0], "mover": lambda: t1.shot(mover=True)[0],
             "more_grain": lambda: t1.shot(grain=3.0, seed=5)[0], "crowd": t2.crowd}[case]()
    assert (run(codes, "v2")[2] > 0.5).mean() < 0.01
