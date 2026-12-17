import numpy as np
import pytest

from tools.t3.agx_toe import mix, drops
from tools.t3.dev_ceiling import check
from tools.t3.ceiling_effect import summarize, EVS
from tools.t3.shadow_factor import rec709, compare


def test_metadata_ceiling_and_identity():
    row = dict(stem="x", clip=1, frame=2, peak_nits=100, storage_ceiling_nits=100, clipped_fraction=0)
    assert check(row, "x", 1002, 100) == 0
    row["peak_nits"] = 101
    with pytest.raises(ValueError):
        check(row, "x", 1002, 100)
    row["clipped_fraction"] = .01
    assert check(row, "x", 1002, 100) == .01
    with pytest.raises(ValueError):
        check(row, "x", 2, 100)


def test_ceiling_effect_requires_coverage_and_reproduction():
    old = dict.fromkeys(EVS, 40.)
    arms = dict(stored=[old]*9, capped=[old]*9, float=[dict.fromkeys(EVS, 39.85)]*9)
    assert summarize(arms, old)["verdict"] == "FAIL"
    arms["float"][2] = None
    assert summarize(arms, old)["verdict"] == "INCOMPLETE"
    with pytest.raises(ValueError):
        summarize(arms, dict.fromkeys(EVS, 39.))


def test_toe_bounds_colour_and_protection():
    peak = np.array([[0., 5., 64., 96., 128., 255.]])
    base = np.tile([1., 2., 3.], (1, 6, 1))
    result = mix(base, base*32, peak)
    np.testing.assert_allclose(result, base*np.array([1,16,16,4,1,1])[:, None])
    np.testing.assert_array_equal(mix(base*0, base, peak), base*0)
    np.testing.assert_allclose(rec709(np.array([0., .01, 1.])), [0., .045, 1.])


def test_drop_guard_needs_adjacent_populated_bins():
    codes = np.repeat([1, 2, 3, 5], [99, 100, 100, 100])
    assert drops(codes, 1/codes) == [3]


def test_shadow_gain_does_not_override_other_failures():
    a = dict(mae=4., cuts=[0], native_cuts=[0], fits=9, trail=1.,
             bands={"shadows": dict(result="FAIL")}, **dict.fromkeys(EVS, 40.))
    b = dict(a, mae=.5, bands={"shadows": dict(result="PASS")})
    assert compare(a,b)["passed"]
    b[EVS[1]] -= .2
    assert compare(a,b)["failed"] == [EVS[1]]
    b["fits"] = 8
    assert compare(a,b)["missing"] == ["fits"]
