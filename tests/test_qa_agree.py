"""tests/qa_agree.py: GitHub runners' last-bit differences pass; anything a reader could see still fails."""
import pytest

from qa_agree import agree

GOLDEN = {"verdict": "PASS", "checks": [{"id": "a", "verdict": "PASS"}], "comparisons": 4,
          "measured": {"exposure_change": {"max": 0.0431142}, "structure": {"pixels_mean": 30326.4, "pixels": 29876},
                       "structure_correlation": 0.872798}}


def changed(path, value):
    import copy
    d = copy.deepcopy(GOLDEN)
    node = d
    for k in path[:-1]:
        node = node[k]
    node[path[-1]] = value
    return d


@pytest.mark.parametrize("path, value", [
    (("measured", "exposure_change", "max"), 0.0431137),         # the Windows runner, 20 Dec 2026
    (("measured", "structure_correlation"), 0.872799),
    (("measured", "structure", "pixels_mean"), 30325.4),         # the Linux runner: one borderline pixel
    (("measured", "structure", "pixels"), 29877),
])
def test_what_the_runners_showed_agrees(path, value):
    agree(GOLDEN, changed(path, value))


@pytest.mark.parametrize("path, value", [
    (("measured", "exposure_change", "max"), 0.0441142),         # a change in the third digit
    (("measured", "structure", "pixels_mean"), 30329.6),         # four pixels on a 30,000-pixel mean
    (("comparisons",), 5),
    (("verdict",), "FAIL"),
    (("checks",), [{"id": "a", "verdict": "FAIL"}]),
    (("measured", "structure"), {"pixels_mean": 30326.4}),
])
def test_anything_larger_still_fails(path, value):
    with pytest.raises(AssertionError):
        agree(GOLDEN, changed(path, value))
