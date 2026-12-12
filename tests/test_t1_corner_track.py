"""T1d: the C++ corner tracker against the OpenCV calls it ports (reports/t1_motion/RESULTS.md, section 11).

These are fidelity tests on synthetic frames: they check the port, not how well it follows a real background. The
thresholds are the ones registered in section 11. The library is built with g++ on first use; without a compiler the
tests are skipped.
"""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np
import pytest

cv2 = pytest.importorskip("cv2")
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "t1_motion"))
import corner_cpp as cc  # noqa: E402

pytestmark = pytest.mark.skipif(cc.compiler() is None, reason="no C++ compiler to build the T1d library")

H_, W_ = 270, 480          # the half-size luma the harness works on
FRAME = np.float64([[0, 0], [W_ - 1, 0], [0, H_ - 1], [W_ - 1, H_ - 1]]).reshape(-1, 1, 2)


def scene(seed: int) -> np.ndarray:
    """A textured 8-bit frame: smooth shading, shapes with corners and edges, a little noise."""
    r = np.random.default_rng(seed)
    a = cv2.GaussianBlur(r.normal(0, 1, (H_, W_)).astype(np.float32), (0, 0), 6)
    a = (a - a.min()) / (a.max() - a.min()) * 160 + 40
    for _ in range(120):
        x, y, c = int(r.integers(0, W_)), int(r.integers(0, H_)), float(r.integers(0, 255))
        if r.random() < 0.5:
            cv2.rectangle(a, (x, y), (x + int(r.integers(4, 40)), y + int(r.integers(4, 40))), c, -1)
        else:
            cv2.circle(a, (x, y), int(r.integers(3, 18)), c, -1)
    a = cv2.GaussianBlur(a, (0, 0), 0.8) + r.normal(0, 1.0, (H_, W_))
    return np.clip(np.round(a), 0, 255).astype(np.uint8)


def moved(g: np.ndarray, H: np.ndarray) -> np.ndarray:
    """The frame seen after the camera moved: a point x of g is at H x in the result."""
    return cv2.warpPerspective(g, H, (W_, H_), flags=cv2.INTER_LINEAR, borderMode=cv2.BORDER_REFLECT)


def homography(dx: float, dy: float, deg: float = 0.0, scale: float = 1.0, px: float = 0.0) -> np.ndarray:
    t = np.deg2rad(deg)
    c, s = scale * np.cos(t), scale * np.sin(t)
    cx, cy = W_ / 2, H_ / 2
    A = np.array([[c, -s, cx - c * cx + s * cy + dx], [s, c, cy - s * cx - c * cy + dy], [px, 0, 1]])
    return A / A[2, 2]


CASES = [(1, homography(3.37, -1.81)), (2, homography(-5.5, 3.25, 0.6, 1.012)),
         (3, homography(1.2, 0.7, -0.4, 0.99, 2e-5)), (4, homography(41.3, -12.6))]


def h_feat(a: np.ndarray, b: np.ndarray):
    """Step 26d's H_feat, inline (tools/step26d/motion_confidence.py)."""
    p = cv2.goodFeaturesToTrack(a, 800, 0.005, 6)
    q, st, _ = cv2.calcOpticalFlowPyrLK(a, b, p, None, winSize=(21, 21), maxLevel=4)
    pb, st2, _ = cv2.calcOpticalFlowPyrLK(b, a, q, None, winSize=(21, 21), maxLevel=4)
    ok = (st[:, 0] == 1) & (st2[:, 0] == 1) & (np.linalg.norm((pb - p)[:, 0], axis=1) < 0.5)
    H, _ = cv2.findHomography(p[ok], q[ok], cv2.RANSAC, 1.0)
    return H


def corner_shift(H1: np.ndarray, H2: np.ndarray) -> np.ndarray:
    return np.linalg.norm(cv2.perspectiveTransform(FRAME, H1) - cv2.perspectiveTransform(FRAME, H2), axis=2).ravel()


@pytest.mark.parametrize("seed", [1, 2, 3])
def test_t1d_corners_are_opencvs(seed):
    g = scene(seed)
    ref = cv2.goodFeaturesToTrack(g, 800, 0.005, 6).reshape(-1, 2).astype(int)
    mine = cc.corners(g).astype(int)
    assert len(ref) > 100
    found = set(map(tuple, mine.tolist()))
    share = np.mean([tuple(p) in found for p in ref.tolist()])
    assert share >= 0.95, share                                     # registered: at least 95 % at the same pixel
    assert abs(len(mine) - len(ref)) <= 0.05 * len(ref)


@pytest.mark.parametrize("seed,H", CASES)
def test_t1d_tracks_are_opencvs(seed, H):
    a = scene(seed)
    b = moved(a, H)
    p = cv2.goodFeaturesToTrack(a, 800, 0.005, 6)
    q, st, _ = cv2.calcOpticalFlowPyrLK(a, b, p, None, winSize=(21, 21), maxLevel=4)
    pb, st2, _ = cv2.calcOpticalFlowPyrLK(b, a, q, None, winSize=(21, 21), maxLevel=4)
    mine, ok = cc.track(a, b, p.reshape(-1, 2))
    st = st.ravel().astype(bool)
    assert np.mean(st == ok) >= 0.95
    # The tracks H_feat keeps (found both ways within 0.5 px). Where both trackers have lost the point (the 41 px pan
    # loses most of them: a median 20 px from the truth for each), they wander apart on rounding.
    kept = st & ok & (st2.ravel() == 1) & (np.linalg.norm((pb - p)[:, 0], axis=1) < 0.5)
    assert kept.sum() >= 30
    d = np.linalg.norm(q.reshape(-1, 2)[kept] - mine[kept], axis=1)
    assert np.median(d) <= 0.02, np.median(d)                       # registered
    assert np.percentile(d, 95) <= 0.1, np.percentile(d, 95)        # registered


@pytest.mark.parametrize("seed,H", CASES)
def test_t1d_ransac_is_opencvs(seed, H):
    a = scene(seed)
    b = moved(a, H)
    p = cv2.goodFeaturesToTrack(a, 800, 0.005, 6)
    q, st, _ = cv2.calcOpticalFlowPyrLK(a, b, p, None, winSize=(21, 21), maxLevel=4)
    src = p[st.ravel() == 1].reshape(-1, 2).astype(np.float32)
    dst = q[st.ravel() == 1].reshape(-1, 2).astype(np.float32).copy()
    r = np.random.default_rng(seed)
    out = r.choice(len(dst), len(dst) // 4, replace=False)         # a quarter of the matches made wrong
    dst[out] += r.uniform(-30, 30, (len(out), 2)).astype(np.float32)
    ref, _ = cv2.findHomography(src, dst, cv2.RANSAC, 1.0)
    mine, mask = cc.ransac(src, dst)
    assert mine is not None and mask.sum() >= 12
    assert corner_shift(ref, mine).max() <= 0.05                    # registered


@pytest.mark.parametrize("seed,H", CASES)
def test_t1d_whole_tracker_is_h_feat(seed, H):
    a = scene(seed)
    b = moved(a, H)
    ref = h_feat(a, b)
    mine, share = cc.h_corner(a, b)
    assert mine is not None and share > 0.5
    assert corner_shift(ref, mine).max() <= 0.05
    assert corner_shift(H, mine).max() <= 0.25                      # and it finds the motion that was applied


def test_t1d_flat_frame_has_no_homography():
    flat = np.full((H_, W_), 128, np.uint8)
    assert len(cc.corners(flat)) == 0
    assert cc.h_corner(flat, flat) == (None, 0.0)


def test_t1d_too_few_matches_has_no_ransac():
    src = np.float32([[0, 0], [10, 0], [0, 10]])
    assert cc.ransac(src, src) == (None, None)
