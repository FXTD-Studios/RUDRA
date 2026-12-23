import numpy as np
import pytest

from tools.h0.h25_coordinate import offsets,render,h23


def test_minimum_slope_matches_discrete_dynamic_program():
    # Four integer interval domains give optimal slopes on a 1/6 grid
    # (distances 1, 2, 3). Independently minimize the worst step by DP.
    rng = np.random.default_rng(25)
    grid = np.arange(-12,13)
    step = abs(grid[:,None]-grid[None,:])
    for _ in range(100):
        lo,hi = np.sort(rng.integers(-2,3,(2,4)),axis=0)
        valid = (grid>=lo[:,None]*6)&(grid<=hi[:,None]*6)
        cost = np.where(valid[0],0,100)
        for v in valid[1:]:
            cost = np.where(v,np.maximum(cost[:,None],step).min(0),100)
        x,s = offsets(lo[:,None].astype(float),hi[:,None].astype(float),
                      np.ones((4,1),bool),np.zeros((3,1),bool))
        np.testing.assert_allclose(s,cost.min()/6,atol=1e-10)
        assert np.all(x[:,0]>=lo-1e-10) and np.all(x[:,0]<=hi+1e-10)
        assert max(abs(np.diff(x[:,0])))==pytest.approx(cost.min()/6)


def test_linked_frames_share_offset_and_disabled_blocks_split():
    lo = np.array([1,0,-1,0,-2,-1.])[:,None]
    hi = np.array([2,2,2,0,-.5,1.])[:,None]
    active = np.array([1,1,1,0,1,1],bool)[:,None]
    linked = np.array([1,0,0,0,0],bool)[:,None]
    x,s = offsets(lo,hi,active,linked)
    np.testing.assert_allclose(x.ravel(),[1,1,1,0,-.5,-.5])
    assert not s.any()


def test_switch_constraint_reaches_adjacent_run_without_scoring_inputs():
    src = np.repeat(np.array([250,240,230,230],np.uint8)[:,None,None,None],3,axis=-1)
    codes = src.astype(np.uint16)*257
    p = np.repeat(np.array([300.,303.,330.,331.])[:,None,None,None],3,axis=-1)
    arrays = p,codes,src,p/2
    outputs,active,_ = render(arrays)
    adjusted = outputs["coordinated"]
    assert not active[0].any()
    np.testing.assert_array_equal(adjusted[0],p[0])
    assert adjusted[1,0,0,0]>300
    assert adjusted[2,0,0,0]>320
    assert outputs["direction"][2,0,0,0]<170
    np.testing.assert_allclose(adjusted[1:]/p[1:],adjusted[1,0,0,0]/303,atol=.0002)


def test_shot_isolation_and_protection():
    rng = np.random.default_rng(25)
    frames = rng.integers(200,256,(9,5,6,3),dtype=np.uint8)
    frames[:,0] = 165
    p = rng.uniform(10,990,frames.shape)
    arrays = p,frames.astype(np.uint16)*257,frames,rng.uniform(1,1600,p.shape)
    out,enabled,_ = render(arrays,(0,3,7))
    whole = out["coordinated"]
    pieces = [render(tuple(x[i:j] for x in arrays))[0]["coordinated"]
              for i,j in ((0,3),(3,7),(7,9))]
    np.testing.assert_array_equal(whole,np.concatenate(pieces))
    np.testing.assert_array_equal(whole[~enabled],p[~enabled])
    assert whole.max()<=h23.a.h.LIMIT
