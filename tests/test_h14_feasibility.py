import numpy as np
import pytest

from tools.h0.h14_feasibility import oracle, h, measure, summarize


def test_panel_requires_matching_scenes_and_preserves_missing_support():
    rows = [dict(scene=i, clip=(i,look), look=look, n=49)
            for i in range(25) for look in ("aces1","aces2")]
    assert summarize(rows)=={"aces1":{}, "aces2":{}}
    rows[-1]["scene"] = 25
    with pytest.raises(ValueError, match="same 25"):
        summarize(rows)
    with pytest.raises(ValueError, match="50 distinct"):
        summarize(rows[:-1])


def neutral(values, dtype=float):
    return np.repeat(np.array(values, dtype=dtype)[None,:,None], 3, axis=-1)


@pytest.mark.parametrize("fade", [False, True])
def test_guards(fade):
    base = neutral([100,100,100,0,1100,100])
    src = neutral([165,200,200,200,200,220], np.uint8)
    decoded = neutral([220,165,250,220,220,220], np.uint16)*257
    result = oracle(base, neutral([300]*6), src, decoded, fade)
    np.testing.assert_array_equal(result[:,:5], base[:,:5])
    np.testing.assert_allclose(result[:,5], 300, atol=.05)


def test_gain_limit_and_feather():
    base = neutral([100,100,400,100])
    src = neutral([220,220,220,175], np.uint8)
    decoded = src.astype(np.uint16)*257
    target = neutral([0,1000,3000,200])
    direct = oracle(base,target,src,decoded,False)
    smooth = oracle(base,target,src,decoded,True)
    np.testing.assert_allclose(direct, neutral([25,400,1000,200]), rtol=.0002)
    assert np.max(direct)<=h.LIMIT
    assert 100 < smooth[0,3,0] < direct[0,3,0]


def test_motion_uses_reference_change():
    src = np.full((9,32,64,3),220,np.uint8)
    base = np.full(src.shape,300.)
    truth = base.copy()
    truth[::2] = 450
    result = measure(base,src.astype(np.uint16)*257,src,truth)
    assert result["hard"]["motion_pairs"]==8*32*64
    assert result["shipped"]["motion"]==pytest.approx(np.log2(1.5))
    assert result["hard"]["motion"]<.001
    assert result["feather"]["motion"]<.001
