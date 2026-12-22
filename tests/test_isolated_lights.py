"""Isolated clipped highlights. Verify the current mask, identity and cut handling."""
import numpy as np
import pytest

pytest.importorskip("cv2")

from rudra.genfill.composite import _highlight_support, _steady_light_levels, finish_rerender


def frame(x, background=50):
    codes = np.full((144, 240, 3), background, np.uint8)
    codes[40:64, x:x + 30] = 255
    return codes


def step(state, codes, value):
    light = _highlight_support(codes, codes[..., 0] == 255, state)
    y = np.full(codes.shape[:2], value, np.float32)
    mix = np.ones_like(y)
    mix[40, :] = 0
    _steady_light_levels(y, mix, light)
    return y


def test_translation_follows_the_core_without_dragging_a_trail():
    state = {}
    step(state, frame(40), 1.0)
    y = step(state, frame(46), 1.5)
    assert 1.0 < y[50, 60] < 1.15
    assert np.all(y[40] == 1.5)
    assert np.all(y[:, :46] == 1.5)
    assert np.all(y[:, 76:] == 1.5)


@pytest.mark.parametrize('why', ['cut', 'ambiguous', 'jump', 'lost', 'stationary', 'occlusion'])
def test_rejects_uncertain_matches(why):
    state = {}
    step(state, frame(40), 1.0)
    codes = frame(44)
    if why == 'cut':
        codes = frame(44, 130)
    if why == 'ambiguous':
        codes[40:64, 125:155] = 255
    if why == 'jump':
        codes = frame(115)
    if why == 'lost':
        step(state, np.zeros_like(codes), 1.0)
    if why == 'stationary':
        codes = frame(40)
    if why == 'occlusion':
        codes[40:64, 56:59] = 50
    assert np.all(step(state, codes, 1.5) == 1.5)


def test_filament_is_lifted_only_inside_the_current_neutral_clip():
    codes = np.full((144, 240, 3), 45, np.uint8)
    codes[34:38, 30:150] = 255
    codes[90:94, 30:150, 0] = 255
    master = (codes.astype(np.float32) / 255) ** 2.4
    weight = (codes.max(-1) == 255).astype(np.float32)
    def render(**kwargs):
        return finish_rerender(np.full_like(master, 3.0), master, master, codes, weight,
                               level=3.3, hue='source', state={}, **kwargs)
    base = render()
    np.testing.assert_array_equal(base, render(isolated_lights=False))
    corrected = render(isolated_lights=True)
    assert corrected[35, 60, 0] > base[35, 60, 0]
    outside = codes.min(-1) < 253
    np.testing.assert_array_equal(corrected[outside], base[outside])


def test_compressed_white_moves_despite_small_boundary_change():
    state = {}
    a = frame(40)
    b = frame(44)
    a[a == 255] = 251
    b[b == 255] = 252
    b[40, 44:47] = 50
    # Source support can include near-white codes, as in the v5 finish.
    for im, value in ((a, 1.0), (b, 1.4)):
        regions = _highlight_support(im, im.min(-1) >= 240, state)
        y = np.full(im.shape[:2], value, np.float32)
        _steady_light_levels(y, np.ones_like(y), regions)
    assert y[52, 54] < 1.1
    assert y[40, 45] == np.float32(1.4)


def test_empty_frame_discards_the_previous_motion_reference():
    state = {}
    step(state, frame(40), 1.0)
    a = frame(44)
    master = a.astype('f') / 255
    finish_rerender(master, master, master, a, np.zeros(a.shape[:2], 'f'),
                    level=3.3, state=state, isolated_lights=True)
    assert 'lights' not in state
    assert np.all(step(state, frame(48), 1.5) == 1.5)
