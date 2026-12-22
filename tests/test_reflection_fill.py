import json
import sys
from pathlib import Path

import numpy as np
import pytest

cv2 = pytest.importorskip('cv2')
OpenEXR = pytest.importorskip('OpenEXR')
pytest.importorskip('diffusers')
pytest.importorskip('PyOpenColorIO')
sys.path.insert(0, str(Path(__file__).resolve().parent))

from rudra.genfill.run import reflection_detail, reflection_mask, read_frame, fill_master


def test_detail_is_bounded_and_does_not_relight():
    base = np.full((16, 16, 3), [.1, .2, .4], np.float32)
    proposal = np.full_like(base, 100)
    w = np.zeros((16, 16), np.float32)
    w[3:12, 3:12] = 1
    assert np.allclose(reflection_detail(base, proposal, w)[0], base, atol=1e-6)
    proposal[6, 6] = 1
    proposal[7, 7] = np.nan
    actual, alpha = reflection_detail(base, proposal, w)
    assert np.array_equal(actual[w == 0], base[w == 0])
    assert alpha[7, 7] == 0
    assert np.allclose(actual[6, 6], base[6, 6] / np.sqrt(2))
    assert np.isfinite(actual).all()


def test_reflection_exr(tmp_path):
    from genfill_tiny import tiny_fill
    from rudra.aces_view import ACES2View
    from rudra.genfill.masks import MaskSettings
    from rudra.genfill.model import FillSettings
    from rudra.genfill.synthetic import write_master
    master, out = tmp_path / 'master', tmp_path / 'filled'
    write_master(master, n=5)
    paths = sorted(master.glob('*.exr'))
    for i, p in enumerate(paths):
        f = OpenEXR.File(str(p))
        f.header()['rudra:provenance'] = json.dumps({'rudra:reflectionFill': 'unresolved-v1'})
        f.write(str(p))
        fr = read_frame(p)
        mask = np.zeros(fr['ap1'].shape[:2], np.uint8)
        side = p.with_suffix('.reflection.png')
        if i:
            mask[10:30, 10:30] = 255
        else:
            with pytest.raises(ValueError):
                reflection_mask(fr)
            cv2.imwrite(str(side), mask[:2])
            with pytest.raises(ValueError):
                reflection_mask(fr)
        assert cv2.imwrite(str(side), mask)
    report = fill_master(master, out, tiny_fill(), ACES2View(), FillSettings(steps=2, seed=3),
                         MaskSettings(), window=5, overlap=2, max_area=48 * 64)
    assert 'reflection' in report['contract']
    count = 0
    for p in paths:
        before, after = read_frame(p), read_frame(out / p.name)
        changed = (before['ap1'] != after['ap1']).any(-1)
        assert not changed[reflection_mask(before) == 0].any()
        assert 'rudra:reflectionFill' not in after['header']
        count += changed.sum()
    assert count > 0
