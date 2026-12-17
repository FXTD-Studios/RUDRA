import numpy as np
import pytest
from tools.h0 import h45_pixel as run


@pytest.mark.parametrize("mode",["gentle","lift"])
def test_pixel_limits(mode):
    d=np.array([[0.,.01,.03,.06,.07,.3,-.01,-.06,.08]])
    step=np.array([[0.,.01,.0625,.06,.07,.3,-.01,-.06,.08]])
    ones=np.ones_like(d)
    bright=ones>0
    bright[0,-1]=False
    args=(ones,ones,bright,bright,ones>0,mode)
    y=run.guard(d,step,*args)
    expected=[[0.,.01+(1/128 if mode=="gentle" else 1/64),.0625,.0625,.07+1/128,.3,-.01+1/128,-.06+1/32,.08]]
    np.testing.assert_allclose(y,expected)
    assert np.all(y*d>=0)
    np.testing.assert_allclose(run.guard(d[:,:2],step[:,:2],*(x[:,:2] for x in args[:-1]),mode),y[:,:2])


@pytest.mark.parametrize("mode",["gentle","lift"])
def test_render_limits_and_cuts(mode):
    rng=np.random.default_rng(45)
    light=rng.uniform(300,999,(7,4,5,3))
    codes=rng.integers(252,256,light.shape,dtype=np.uint16)*257
    codes[:,0]=100*257
    out=run.render(light,codes,mode,(0,1,4))
    np.testing.assert_array_equal(out,np.concatenate([run.render(light[i:j],codes[i:j],mode)
        for i,j in ((0,1),(1,4),(4,7))]))
    np.testing.assert_array_equal(out[:,0],light[:,0])
    assert out.max()<=run.a.h.LIMIT

