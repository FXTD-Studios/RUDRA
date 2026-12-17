import numpy as np
import pytest

from tools.h0.h23_direction import project, enforce, boundaries, render, log_y


def setup_interval():
    active = np.array([0,1,1,0],bool)[:,None,None]
    links = np.array([0,1,0],bool)[:,None,None]
    return active,links


@pytest.mark.parametrize("gain,expected",[(4,.45),(.25,-.9)])
def test_opposed_limits_constrain_both_ends(gain,expected):
    active,links = setup_interval()
    log = np.array([0,1,1,1.5])[:,None,None]
    out,stats = project(log,links,active,np.full(log.shape,float(gain)),(0,))
    assert stats["opposing"]==stats["two_sided"]==stats["reduced"]==1
    np.testing.assert_allclose(np.log2(out[active]),expected)


def test_flat_edge_forces_unity_unless_cut():
    active,links = setup_interval()
    log = np.array([1,1,1,0.])[:,None,None]
    gain = np.full(log.shape,2.)
    out,stats = project(log,links,active,gain,(0,))
    assert stats["flat"]==1
    assert np.all(out[active]==1.)
    np.testing.assert_array_equal(project(log,links,active,gain,(0,1))[0],gain)
    with pytest.raises(ValueError,match="cut"):
        boundaries(active,links,(0,2))


def test_rounding_fallback_reverts_whole_run():
    active,links = setup_interval()
    light = np.repeat(np.array([200.,201.,250.,240.])[:,None,None,None],3,axis=-1)
    out = light.copy()
    out[1],out[2] = 200.,249.
    revert = enforce(light,out,links,active,(0,))
    np.testing.assert_array_equal(revert,active)
    np.testing.assert_array_equal(out,light)


def test_render_preserves_signs_and_isolates_shots():
    frames = np.full((6,2,2,3),240,np.uint8)
    frames[::3] = 250
    codes = frames.astype(np.uint16)*257
    light = np.broadcast_to(np.array([300,301,302,300,302,303.])[:,None,None,None],frames.shape).copy()
    inputs = light,codes,frames,light/3
    out,active,_,stats = render(inputs,(0,3))
    assert stats["switches"]==8 and stats["reduced"]==8
    assert stats["retained"]<stats["requested"]
    assert np.all(np.diff(log_y(out["direction"]),axis=0)[::3]>0)
    shots = [render(tuple(x[i:i+3] for x in inputs))[0]["direction"] for i in (0,3)]
    np.testing.assert_array_equal(out["direction"],np.concatenate(shots))
    np.testing.assert_array_equal(out["direction"][~active],light[~active])
