"""T1: the block-vector homography on synthetic frames with a known answer (motion only; no quality claim)."""
import sys
from pathlib import Path

import numpy as np
import pytest

cv2 = pytest.importorskip("cv2")
REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "t1_motion"))
import block_homography as bh  # noqa: E402

H, W = 270, 480


def texture(seed, h=H, w=W):
    rng = np.random.default_rng(seed)
    smooth = cv2.GaussianBlur(rng.normal(0, 1, (h, w)).astype(np.float32), (0, 0), 8)
    fine = cv2.GaussianBlur(rng.normal(0, 1, (h, w)).astype(np.float32), (0, 0), 1.2)
    y = 128 + smooth / smooth.std() * 40 + fine / fine.std() * 18
    return np.clip(np.round(y), 0, 255).astype(np.uint8)


def warp(g, Hm):
    """k with k(H x) = t(x)."""
    return cv2.warpPerspective(g, Hm, (g.shape[1], g.shape[0]), flags=cv2.INTER_CUBIC, borderMode=cv2.BORDER_REFLECT)


def map_error(Ha, Hb, margin=40):
    yy, xx = np.mgrid[margin:H - margin:10, margin:W - margin:10].astype(np.float64)
    ax, ay = bh._apply(Ha, xx, yy)
    bx, by = bh._apply(Hb, xx, yy)
    return float(np.hypot(ax - bx, ay - by).mean())


@pytest.mark.parametrize("Hm", [
    np.array([[1, 0, 5.5], [0, 1, -3.25], [0, 0, 1]], np.float64),                        # a pan
    np.array([[1.02, 0.01, -2.0], [-0.01, 1.02, 1.5], [0, 0, 1]], np.float64),           # zoom and a little roll
    np.array([[1.0, 0.02, 3.0], [0.0, 1.0, 0.0], [2e-5, 0, 1]], np.float64),             # perspective
])
def test_a_known_camera_motion_is_recovered(Hm):
    g = texture(1)
    est, share, inl, _, _ = bh.h_block(g, warp(g, Hm))
    assert est is not None and share > 0.5
    assert map_error(est, Hm) < 0.2          # pixels, at half size


def test_an_opaque_mover_does_not_bend_the_background():
    g = texture(2)
    Hm = np.array([[1, 0, 4.0], [0, 1, 1.0], [0, 0, 1]], np.float64)
    k = warp(g, Hm)
    patch = texture(3, 100, 140)
    g2, k2 = g.copy(), k.copy()
    g2[80:180, 150:290] = patch                       # a mover that is 11 % of the frame
    k2[86:186, 138:278] = patch                       # and moves its own way
    est = bh.h_block(g2, k2)[0]
    assert est is not None and map_error(est, Hm) < 0.3


def test_a_flat_frame_has_no_motion_to_fit():
    g = np.full((H, W), 128, np.uint8)
    assert bh.h_block(g, g)[0] is None


def test_the_local_version_follows_two_planes_better_than_one_homography():
    g = texture(4)
    k = np.empty_like(g)
    k[:, :W // 2] = np.roll(g, 2, axis=1)[:, :W // 2]      # near half moves 2 px
    k[:, W // 2:] = np.roll(g, 6, axis=1)[:, W // 2:]      # far half 6 px: parallax no homography fits
    loc = bh.h_block_local(g, k)
    glob = bh.h_block(g, k)[0]
    assert loc is not None and glob is not None
    mx, my, refined = loc
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float64)
    truth = np.where(xx < W // 2, xx + 2, xx + 6)
    band = (np.abs(xx - W // 2) > 60) & (xx > 30) & (xx < W - 30)   # away from the step and the border
    gx, _ = bh._apply(glob, xx, yy)
    assert refined >= 4
    assert np.abs(mx - truth)[band].mean() < 0.5 * np.abs(gx - truth)[band].mean()


def test_t1b_reaches_a_pan_beyond_the_block_search():
    big = texture(5, H + 120, W + 200)
    g = big[60:60 + H, 100:100 + W]
    k = big[60 - 14:60 - 14 + H, 100 + 58:100 + 58 + W]          # the camera moved 58 px right, 14 px up
    truth = np.array([[1, 0, -58.0], [0, 1, 14.0], [0, 0, 1]])   # where t's pixels are found in k
    est = bh.h_block(g, k)[0]
    assert est is not None and map_error(est, truth) < 0.2
    v1 = bh.h_block(g, k, bh.SET_V1)[0]                          # v1's reach is +-24 px: it does not find it
    assert v1 is None or map_error(v1, truth) > 1.0


def test_t1c_lucas_kanade_finds_the_fraction_of_a_pixel():
    g = texture(6)
    Hm = np.array([[1, 0, 3.37], [0, 1, -1.81], [0, 0, 1]], np.float64)
    k = warp(g, Hm)
    v3 = bh.h_block(g, k)[0]
    v2 = bh.h_block(g, k, bh.SET_V2)[0]
    assert map_error(v3, Hm) < 0.05
    assert map_error(v3, Hm) < map_error(v2, Hm)


def test_t1c_leaves_out_blocks_on_a_single_edge():
    yy, xx = np.mgrid[0:H, 0:W]
    stripes = (128 + 60 * np.sin(xx / 6.0)).astype(np.uint8)          # vertical stripes: position along y unknown
    stripes[:, :W // 2] = texture(7)[:, :W // 2]                        # texture on the left half
    centres, vec, kept = bh.block_vectors(stripes, stripes)
    right = centres[:, 0] > W // 2 + 16
    assert kept[~right].mean() > 0.5 and kept[right].mean() < 0.05
