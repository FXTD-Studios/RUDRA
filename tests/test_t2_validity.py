"""T2: validity per observation on synthetic shots whose answer is known (26d's four, ported, and two for clipping).

These check the method's logic, not its real-world quality (reports/t2_validity/RESULTS.md).
"""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np
import pytest

cv2 = pytest.importorskip("cv2")
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "t2_validity"))
import validity as va  # noqa: E402

W, H = 240, 160


def texture(seed: int, w: int, h: int, sigma=1.5, lo=30.0, hi=220.0) -> np.ndarray:
    a = cv2.GaussianBlur(np.random.default_rng(seed).random((h, w)).astype(np.float32), (0, 0), sigma)
    a = (a - a.min()) / (np.ptp(a) + 1e-9)
    return (lo + (hi - lo) * a).astype(np.float32)


def frame(img: np.ndarray, seed: int, grain=1.0, clip_code=250) -> va.Frame:
    g = np.clip(np.round(img + np.random.default_rng(seed).normal(0, grain, img.shape)), 0, 255).astype(np.uint8)
    f = va.Frame(g, g >= clip_code)
    f.sigma = va.noise_curve(g)
    return f


def pan(dx: float) -> np.ndarray:
    """t -> k for a background that moved dx px to the left in k: x in t is at x - dx in k."""
    return np.array([[1, 0, -dx], [0, 1, 0], [0, 0, 1]], np.float64)


BG = texture(1, W + 60, H)


def bg_at(i: int) -> np.ndarray:
    return BG[:, 30 + i: 30 + i + W].copy()        # the camera pans 1 px a frame: content moves left


def test_t2_grain_only_is_static():
    t, k = frame(bg_at(0), 10), frame(bg_at(2), 11)
    cls = va.classify(t, k, pan(2))
    inner = np.zeros((H, W), bool)
    inner[4:-4, 4:-4 - 2] = True
    assert (cls[inner] == va.STATIC).mean() >= 0.98


def test_t2_an_opaque_mover_is_never_static():
    fg = texture(2, 40, 40, 1.0, 60, 200)
    a, b = bg_at(0), bg_at(2)
    a[60:100, 80:120] = fg                         # in t at x 80..119
    b[60:100, 86:126] = fg                         # in k: moved 6 px right while the background moved 2 left
    t, k = frame(a, 12), frame(b, 13)
    cls = va.classify(t, k, pan(2))
    on_t = np.zeros((H, W), bool)
    on_t[60:100, 80:120] = True
    on_k = np.zeros((H, W), bool)
    on_k[60:100, 88:128] = True                    # pixels of t whose background point lies under the mover in k
    bad = on_t | on_k
    assert (cls[bad] == va.STATIC).mean() <= 0.01
    assert (cls[60:100, 84:116] == va.SCENE).mean() >= 0.3     # the mover's own motion is found on much of it
    far = np.zeros((H, W), bool)
    far[4:50, 4:-6] = True
    assert (cls[far] == va.STATIC).mean() >= 0.95


def test_t2_a_transparent_layer_is_not_static():
    layer = texture(3, W + 60, H, 2.0, 0, 60)
    a, b = bg_at(0), bg_at(2)
    a[40:120, 60:180] += layer[40:120, 0:120]
    b[40:120, 60:180] += layer[40:120, 9:129]      # the layer moves 9 px the other way
    cls = va.classify(frame(a, 14), frame(b, 15), pan(2))
    assert (cls[48:112, 68:172] == va.STATIC).mean() <= 0.02


def test_t2_a_wrong_motion_is_not_static():
    t, k = frame(bg_at(0), 16), frame(bg_at(2), 17)
    assert (va.classify(t, k, pan(5), va.SET_V1)[8:-8, 8:-12] == va.STATIC).mean() <= 0.02   # v1: 3 px off
    assert (va.classify(t, k, pan(10))[8:-8, 8:-20] == va.STATIC).mean() <= 0.02           # T2b: 8 px off
    assert (va.classify(t, k, None) == va.INVALID).all()


def test_t2b_the_refinement_corrects_a_small_error():   # kept in the code, switched off (RESULTS.md section 4)
    t, k = frame(bg_at(0), 24), frame(bg_at(2), 25)
    cls, mx, my, info = va.classify_ex(t, k, pan(3.5), dict(va.SET, refine=True))      # 1.5 px off
    xx = np.arange(W, dtype=np.float32)[None, :]
    inner = (slice(16, -16), slice(16, -16))
    assert np.abs((mx - (xx - 2))[inner]).max() < 0.1          # the map lands where the content went
    assert (cls[inner] == va.STATIC).mean() >= 0.95
    assert info["tiles_accepted"] > 0.5


def test_t2b_a_warp_that_explains_nothing_rejects_the_pair():
    t, k = frame(bg_at(0), 26), frame(texture(9, W, H), 27)  # k is another picture altogether
    cls, _, _, info = va.classify_ex(t, k, pan(2))
    assert info["rejected"] and (cls == va.INVALID).all()


def test_t2_a_clipped_area_moving_with_the_background_is_static():
    a, b = bg_at(0), bg_at(2)
    a[50:110, 70:150] = 255                        # a clipped window, part of the background
    b[50:110, 68:148] = 255                        # in k it has moved with the background, 2 px left
    cls = va.classify(frame(a, 18), frame(b, 19), pan(2))
    inner = cls[58:102, 78:142]
    assert (inner == va.STATIC).mean() >= 0.9


def test_t2_a_clipped_mover_is_not_static():
    a, b = bg_at(0), bg_at(2)
    yy, xx = np.mgrid[0:H, 0:W]
    a[(yy - 80) ** 2 + (xx - 100) ** 2 < 25 ** 2] = 255        # a clipped light
    b[(yy - 80) ** 2 + (xx - 110) ** 2 < 25 ** 2] = 255        # moved 10 px right; the background moved 2 left
    cls = va.classify(frame(a, 20), frame(b, 21), pan(2))
    inside_light = (yy - 80) ** 2 + (xx - 100) ** 2 < 22 ** 2
    assert (cls[inside_light] == va.STATIC).mean() <= 0.01


def test_t2_outside_the_neighbour_is_invalid():
    t, k = frame(bg_at(0), 22), frame(bg_at(10), 23)
    cls = va.classify(t, k, pan(10))
    assert (cls[:, :10] == va.INVALID).all()
