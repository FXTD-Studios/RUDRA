"""1.5 Step 6: rudra.genfill.stripes (horizontal stripes inside the fill, for the QC report)."""
import numpy as np

from rudra.genfill.stripes import STRIPE_LIMIT_STOPS, StripeMeter, stripe_level


def _fill(stripes: float, seed: int = 0):
    rng = np.random.default_rng(seed)
    H, W = 240, 320
    y = np.arange(H)[:, None]
    texture = rng.normal(0.0, 0.04, (H, W))                               # isotropic grain, in stops
    log = 2.0 + texture + stripes * np.sin(2 * np.pi * y / 12.0)           # bands 12 rows apart
    rgb = np.repeat(np.exp2(log)[..., None], 3, -1).astype(np.float32)
    alpha = np.zeros((H, W), np.float32)
    alpha[20:220, 20:300] = 1.0
    return rgb, alpha


def test_stripes_are_seen_and_texture_is_not():
    clean = stripe_level(*_fill(0.0))
    striped = stripe_level(*_fill(0.08))
    assert clean is not None and striped is not None
    assert clean < STRIPE_LIMIT_STOPS < striped


def test_vertical_stripes_are_not_horizontal_ones():
    rgb, alpha = _fill(0.08)
    assert stripe_level(np.ascontiguousarray(rgb.transpose(1, 0, 2)), np.ascontiguousarray(alpha.T)) < STRIPE_LIMIT_STOPS


def test_a_small_fill_is_not_measured():
    rgb, alpha = _fill(0.08)
    small = np.zeros_like(alpha)
    small[100:120, 100:120] = 1.0
    assert stripe_level(rgb, small) is None


def test_meter_samples_and_reports():
    m = StripeMeter(every=4)
    for i in range(10):
        m.add(i, *_fill(0.08 if i == 8 else 0.0, seed=i), last=i == 9)
    r = m.report()
    assert r['fill_stripes_frames'] == 4                 # frames 0, 4, 8 and the last
    assert r['fill_stripes_pass'] is False and r['fill_stripes_worst_frame'] == 8
    assert StripeMeter().report()['fill_stripes_pass'] is None
