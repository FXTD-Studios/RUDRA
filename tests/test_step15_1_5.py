"""1.5 Step 15: clean skies (tools/step15_clean.py, tools/banding_index.py, tools/step15_study.py)."""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np
import pytest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))

import banding_index as bi  # noqa: E402
import step15_clean as cl  # noqa: E402


def _sky(h=270, w=480):
    y = np.linspace(0, 1, h)[:, None, None]
    x = np.linspace(0, 1, w)[None, :, None]
    lin = (0.3 + 0.6 * (1 - y) + 0.05 * x) * np.array([0.8, 0.9, 1.0])
    return np.rint(np.clip(np.broadcast_to(lin, (h, w, 3)) ** (1 / 2.4), 0, 1) * 255)


def test_every_stage_at_zero_is_the_identity():
    c = _sky()
    assert cl.deband(c, 0, 8) is c
    t = cl.Temporal(0)
    assert t(c) is c
    out = cl.clean(c.astype(np.uint8), lossy=True, tau=0, scope="lossy", temporal=cl.Temporal(0))
    assert np.array_equal(out, c)
    c8 = c.astype(np.uint8)
    assert cl.spp(c8, 0) is c8


def test_deband_smooths_steps_and_keeps_edges():
    c = _sky()
    edge = c.copy(); edge[:, 240:] = edge[:, 240:] - 40
    out = cl.deband(edge, 1.5, 8)
    inner = slice(20, -20)                                                                    # away from the border
    assert np.abs(np.diff(out[inner, 100, 0])).max() < np.abs(np.diff(edge[inner, 100, 0])).max()   # the steps soften
    assert abs((out[:, 235] - out[:, 245]).mean() - 40) < 1.0                                 # the 40-code edge stays


def test_block_grid_and_the_apps_choice():
    rng = np.random.default_rng(0)
    smooth = rng.integers(90, 110, (64, 96)).astype(np.uint8)
    blocks = (np.repeat(np.repeat(rng.integers(60, 200, (8, 12)), 8, 0), 8, 1) + rng.integers(0, 3, (64, 96))).astype(np.uint8)
    assert cl.block_grid(blocks) > 5 and abs(cl.block_grid(smooth) - 1.0) < 0.1
    assert cl.choose_qp([1.8, 1.3, 1.05, 1.0, 0.9]) == 4                       # the first strength under 1.10
    assert cl.choose_qp([1.8, 1.7, 1.6, 1.5, 1.4]) == 8                        # never under: the strongest


@pytest.mark.skipif(__import__("shutil").which("ffmpeg") is None, reason="ffmpeg")
def test_spp_lowers_a_jpeg_grid():
    import cv2
    rng = np.random.default_rng(1)
    y = np.linspace(0, 1, 128)[:, None]; x = np.linspace(0, 1, 192)[None, :]
    sh = (128, 192)
    img = np.clip(np.stack([np.broadcast_to(80 + 120 * y * x, sh), np.broadcast_to(90 + 100 * y, sh),
                            np.broadcast_to(120 + 60 * x, sh)], -1) + rng.normal(0, 2, (128, 192, 3)), 0, 255)
    ok, buf = cv2.imencode(".jpg", img.astype(np.uint8), [cv2.IMWRITE_JPEG_QUALITY, 30])
    jpg = cv2.imdecode(buf, cv2.IMREAD_COLOR)[..., ::-1].copy()
    g0 = cl.block_grid(cl.luma8(jpg))
    assert cl.block_grid(cl.luma8(cl.spp(jpg, 6))) < g0


def test_dither_is_deterministic_bounded_and_unbiased():
    a, b = cl.tpdf((64, 64, 3), 5), cl.tpdf((64, 64, 3), 5)
    assert np.array_equal(a, b) and not np.array_equal(a, cl.tpdf((64, 64, 3), 6))
    assert a.min() >= -1 and a.max() <= 1 and abs(a.mean()) < 0.03
    q = cl.quantise(np.full((256, 256), 0.5004), 10, True)
    assert abs(q.mean() / 1023 - 0.5004) < 2e-4                  # dither keeps the level between codes


def test_temporal_follows_motion_and_averages_noise():
    t = cl.Temporal(0.5)
    rng = np.random.default_rng(1)
    base = np.full((32, 32, 3), 120.0)
    outs = [t(base + rng.normal(0, 0.5, base.shape)) for _ in range(20)]
    assert np.std(outs[-1] - 120) < 0.45
    jump = t(base + 50)
    assert np.abs(jump - 170).mean() < 1.0                         # a real change passes at once


def test_banding_index_sees_bands_and_not_texture():
    h, w = 216, 384
    ramp = np.linspace(400, 412, w)[None, :].repeat(h, 0)
    bands = np.floor(ramp).astype(np.int32)                         # 12 flat bands, 1 code apart
    smooth = np.rint(ramp + np.random.default_rng(2).uniform(-0.5, 0.5, ramp.shape)).astype(np.int32)
    texture = np.random.default_rng(3).integers(300, 700, (h, w))
    assert bi.banding_index(bands) > 3 * max(bi.banding_index(texture), 1e-3)
    assert bi.banding_index(bands) > bi.banding_index(smooth)
    assert bi.banding_index(bands) == bi.banding_index(bands.copy())


def test_collect_refuses_test():
    import step15_study as st
    with pytest.raises(SystemExit):
        st.main(["collect", "--split", "test"])
