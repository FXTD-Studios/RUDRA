"""1.5 Step 17 (configs/experiments/step17_fill_detail_on_master_1_5.json): AI fill v5's detail on the analytic
master's own level, let in only where the source holds nothing (codes 250 to 255). composite.finish_rerender's
level_master, from_code and full_code."""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np
import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
cv2 = pytest.importorskip('cv2')

from rudra.genfill.composite import LUMA_AP1, finish_rerender  # noqa: E402


def lum(x):
    return x @ LUMA_AP1


def scene(code=255, h=96, w=160):
    """A clipped region (the given code) inside a mid-grey frame; the master rises across it in log; the fill is a
    bright, blue, textured picture of its own, far above the master."""
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    codes = np.full((h, w, 3), 120, np.uint8)
    codes[16:80, 24:136] = code
    grey = np.power(codes.astype(np.float32) / 255.0, 2.4)
    master = grey * (2.0 ** (0.5 * xx / w))[..., None]                       # a gentle rise, half a stop across
    texture = 2.0 ** (0.4 * np.sin(xx / 3.0) * np.cos(yy / 4.0))              # fine detail, +-0.4 stop
    fill = (6.0 * texture)[..., None] * np.array([0.7, 1.0, 1.6], np.float32)   # ~2.5 stops over the master, blue
    weight = np.zeros((h, w), np.float32)
    weight[16:80, 24:136] = 1.0
    return codes, grey, master.astype(np.float32), fill.astype(np.float32), weight, texture


def test_the_detail_goes_on_the_masters_own_level():
    codes, source, master, fill, weight, texture = scene(255)
    out = finish_rerender(fill, master, source, codes, weight, hue='source', colour=0.3, level=3.3, white=0.9,
                          level_master=True, from_code=250, full_code=255)
    core = (slice(30, 66), slice(50, 110))                                    # well inside: no fringe, s = 1
    lo, lm = np.log2(lum(out[core])), np.log2(lum(master[core]))
    assert abs(float(np.mean(lo - lm))) < 0.05                                # no brightness added: the master's level
    detail = lo - cv2.GaussianBlur(lo, (0, 0), 6.0)
    want = np.log2(texture[core]) - cv2.GaussianBlur(np.log2(texture[core]), (0, 0), 6.0)
    assert np.corrcoef(detail.ravel(), want.ravel())[0, 1] > 0.9               # the model's detail is there
    assert float(np.std(lo - lm)) > 0.1
    legacy = finish_rerender(fill, master, source, codes, weight, hue='source', colour=0.3, level=3.3, white=0.9)
    assert float(np.mean(np.log2(lum(legacy[core])) - lm)) > 1.0              # v5: its own level, far over the master


def test_it_comes_in_only_from_code_250_and_fully_at_255():
    for code, share in ((245, 0.0), (250, 0.0), (255, 1.0)):
        codes, source, master, fill, weight, _ = scene(code)
        out = finish_rerender(fill, master, source, codes, weight, level=3.3, white=0.9, level_master=True,
                              from_code=250, full_code=255)
        core = (slice(30, 66), slice(50, 110))
        dev = float(np.max(np.abs(np.log2(lum(out[core])) - np.log2(lum(master[core])))))
        if share == 0.0:
            assert dev < 1e-3, code                                           # the master, untouched
        else:
            assert dev > 0.1, code                                            # the detail, whole
    codes, source, master, fill, weight, _ = scene(245)                       # v5's range (tau_high 240 to 253): mixed
    v5 = finish_rerender(fill, master, source, codes, weight, level=3.3, white=0.9)
    assert float(np.max(np.abs(np.log2(lum(v5[30:66, 50:110])) - np.log2(lum(master[30:66, 50:110]))))) > 0.1


def test_outside_the_weight_nothing_changes_and_it_repeats():
    codes, source, master, fill, weight, _ = scene(255)
    kw = dict(hue='source', colour=0.3, level=3.3, white=0.9, level_master=True, from_code=250, full_code=255)
    a = finish_rerender(fill, master, source, codes, weight, **kw)
    b = finish_rerender(fill, master, source, codes, weight, **kw)
    assert np.array_equal(a, b)
    assert np.array_equal(a[weight == 0], fill[weight == 0])
    off = finish_rerender(fill, master, source, codes, weight, hue='source', colour=0.3, level=3.3, white=0.9)
    same = finish_rerender(fill, master, source, codes, weight, hue='source', colour=0.3, level=3.3, white=0.9,
                           level_master=False, from_code=0, full_code=0)
    assert np.array_equal(off, same)                                          # off: v5 exactly
