"""11 Dec 2026 (audit M3): AI fill refuses a master that cuts to another shot, because its windows, mask and
brightness averages, settled weights and re-render state all run on from frame to frame. The cut test itself."""
import numpy as np
import pytest

from rudra.genfill.run import _cut_thumb, is_cut


def _scene(seed, h=90, w=160):
    rng = np.random.default_rng(seed)
    base = rng.random((9, 16, 3)) * 200 + 20
    return np.kron(base, np.ones((10, 10, 1)))[:h, :w].astype(np.float32)


def _codes(x):
    return np.clip(np.rint(x), 0, 255).astype(np.uint8)


def test_another_shot_is_a_cut():
    assert is_cut(_cut_thumb(_codes(_scene(1))), _cut_thumb(_codes(_scene(2))))


@pytest.mark.parametrize('change', ['same', 'noise', 'fade', 'pan', 'flash'])
def test_the_same_shot_changing_is_not_a_cut(change):
    a = _scene(3)
    rng = np.random.default_rng(4)
    b = {'same': a,
         'noise': a + rng.normal(0, 3, a.shape),
         'fade': a * 0.8,
         'pan': np.roll(a, 4, axis=1),
         'flash': a * 1.25 + 20}[change]
    assert not is_cut(_cut_thumb(_codes(a)), _cut_thumb(_codes(b)))


def test_a_cut_to_black_and_back_counts():
    a, black = _codes(_scene(5)), np.zeros((90, 160, 3), np.uint8)
    assert is_cut(_cut_thumb(a), _cut_thumb(black))
    assert not is_cut(_cut_thumb(black), _cut_thumb(black + 3))   # black to black is the same shot
