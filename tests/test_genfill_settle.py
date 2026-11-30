"""1.5 Step 6: rudra.genfill.settle.AlphaSettle (the fill's blend weight settled where the source holds still)."""
import numpy as np
import pytest

from rudra.genfill.settle import AlphaSettle


def _frames(n=12, seed=0, move_at=None):
    rng = np.random.default_rng(seed)
    H, W = 8, 8
    codes = np.full((n, H, W, 3), 252, np.uint8)
    if move_at is not None:
        codes[move_at:, :, :4] = 200                         # the left half moves from that frame on
    master = np.ones((n, H, W, 3), np.float32)
    fill = np.full((n, H, W, 3), 2.0, np.float32)            # one stop over the master
    alpha = np.clip(0.4 + rng.uniform(-0.15, 0.15, (n, H, W)), 0, 1).astype(np.float32)
    alpha[:, :, 6:] = 0.0                                    # columns 6-7: no fill
    out = (1 - alpha[..., None]) * master + alpha[..., None] * fill
    return codes, master, out, alpha


def _lum_steps(out):
    y = out.mean(-1)
    return np.abs(np.diff(np.log2(y), axis=0))


def test_settles_a_jittering_weight_on_still_pixels():
    codes, master, out, alpha = _frames()
    s = AlphaSettle(0.25)
    res = [s.apply(codes[i], master[i], out[i], alpha[i]) for i in range(len(codes))]
    new = np.stack([r[0] for r in res])
    before, after = _lum_steps(out)[:, :, :6], _lum_steps(new)[:, :, :6]
    assert np.percentile(after, 95) < 0.5 * np.percentile(before, 95)
    assert s.settled_pixels > 0


def test_never_fills_a_pixel_the_frame_left_to_the_master():
    codes, master, out, alpha = _frames()
    s = AlphaSettle(0.25)
    for i in range(len(codes)):
        o, a = s.apply(codes[i], master[i], out[i], alpha[i])
        assert np.array_equal(o[:, 6:], out[i][:, 6:])       # gate O: outside the fill, the master bit for bit
        assert np.all(a[:, 6:] == 0)


def test_a_moving_source_pixel_is_written_as_made():
    codes, master, out, alpha = _frames(move_at=6)
    s = AlphaSettle(0.25)
    o6 = None
    for i in range(7):
        o, _ = s.apply(codes[i], master[i], out[i], alpha[i])
        if i == 6:
            o6 = o
    assert np.array_equal(o6[:, :4], out[6][:, :4])          # moved into frame 6: restarted, not averaged


def test_keeps_the_fill_level():
    codes, master, out, alpha = _frames(n=40)
    s = AlphaSettle(0.25)
    new = np.stack([s.apply(codes[i], master[i], out[i], alpha[i])[0] for i in range(len(codes))])
    assert abs(np.median(np.log2(new[:, :, :6].mean(-1))) - np.median(np.log2(out[:, :, :6].mean(-1)))) < 0.02


def test_float_codes_and_no_codes():
    codes, master, out, alpha = _frames()
    s = AlphaSettle(0.5)
    o, a = s.apply(codes[0] / 255.0, master[0], out[0], alpha[0])
    assert np.array_equal(o, out[0])                         # the first frame is written as made
    o, a = s.apply(None, master[1], out[1], alpha[1])
    assert np.array_equal(o, out[1])
    with pytest.raises(ValueError):
        AlphaSettle(0.0)


class _ClipView:
    """A stand-in SDR view: display = min(x, 1) per channel (codes change only below white)."""
    def forward(self, rgb):
        return np.minimum(np.asarray(rgb, np.float32) / 1.5, 1.0)


def test_the_settled_weight_keeps_the_r_contract():
    # PR #109 review: an averaged weight can exceed the one r_safe_blend accepted for this frame. With a view, no
    # 8-bit code of the master's SDR view may change, as r_safe_blend promises for each frame.
    from rudra.genfill.composite import r_safe_blend
    codes, master, _, _ = _frames()
    master = master * 0.5                                      # well below white: weights are limited per frame
    fill = np.full_like(master, 0.9)
    view = _ClipView()
    weights = np.where(np.arange(len(codes))[:, None, None] % 2 == 0, 0.9, 0.05).astype(np.float32)
    weights = np.broadcast_to(weights, master.shape[:3]).copy()
    weights[:, :, 6:] = 0.0
    s = AlphaSettle(0.25)
    for i in range(len(codes)):
        out, alpha = r_safe_blend(master[i], fill[i], weights[i], view)
        o, a = s.apply(codes[i], master[i], out, alpha, view=view)
        assert np.array_equal(np.rint(view.forward(o) * 255), np.rint(view.forward(master[i]) * 255))


def test_a_pixel_too_faint_to_recover_is_written_as_made():
    codes, master, out, alpha = _frames()
    alpha[:] = 0.01                                           # below PURE_FROM_ALPHA everywhere
    out = (1 - alpha[..., None]) * master + alpha[..., None] * 2.0
    s = AlphaSettle(0.25)
    for i in range(len(codes)):
        o, a = s.apply(codes[i], master[i], out[i], alpha[i])
        assert np.array_equal(o, out[i]) and np.array_equal(a, alpha[i])
