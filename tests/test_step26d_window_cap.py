"""Solution 1 prototype's safety cap on known inputs: a broad smooth reflection is kept, thin bright edge residue is
dropped, and no more than half a pixel's light is ever removed."""
import sys
from pathlib import Path

import numpy as np
import pytest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
wc = pytest.importorskip("step26d.window_cap", reason="needs tools/step16_curves (the app's read)")


def test_a_broad_layer_stays_thin_residue_goes_and_the_cap_holds():
    H, W = 240, 320
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    master = np.full((H, W, 3), 0.4, np.float32)
    broad = (0.08 * np.exp(-((xx - 160) ** 2 + (yy - 120) ** 2) / (2 * 60.0 ** 2)))[..., None].repeat(3, -1)
    thin = np.zeros((H, W, 3), np.float32)
    thin[:, 100:102] = 0.15                                   # a 2 px bright line, as an edge misaligned
    S = broad + thin
    Sc = wc.capped(S, master)
    core = (slice(100, 140), slice(140, 180))
    assert Sc[core].mean() > 0.8 * broad[core].mean()         # the reflection is kept
    assert (Sc[:, 100:102] - broad[:, 100:102]).mean() < 0.15 * 0.15   # the line is mostly dropped
    assert np.all(Sc <= 0.5 * master + 1e-6)
    big = np.full((H, W, 3), 0.39, np.float32)
    assert np.all(wc.capped(big, master) <= 0.5 * master + 1e-6)
