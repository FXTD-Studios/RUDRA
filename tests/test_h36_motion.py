import numpy as np
import pytest

from tools.h0.h36_motion import ARMS, a, render, witness


def step(codes,mode,delta):
    rgb=np.repeat(codes[...,None],3,axis=-1).astype(np.uint16)*257
    y=rgb.astype(np.int32)@np.array([2126,7152,722],np.int32)
    return witness(rgb,y,np.ones(y.shape[1:],bool),mode)(delta)


def test_direction_and_peak_requirement():
    src=np.array([[[251,253,246,252,252]],[[252,252,247,252,254]]])
    delta=np.array([[.02,.02,.02,.02,.08]])
    np.testing.assert_allclose(step(src,"local",delta),[[.06,.02,.02,.02,.095]])
    np.testing.assert_allclose(step(src,"cap",delta),delta)


def test_neighbour_evidence():
    src=np.full((2,3,3),252)
    src[1]+=1
    src[1,1,1]=252
    delta=np.full((1,9),.02)
    assert step(src,"local",delta)[0,4]==.02
    assert step(src,"spatial",delta)[0,4]==.06


@pytest.mark.parametrize("mode",ARMS)
def test_cut_isolation_and_peak(mode):
    rng=np.random.default_rng(36)
    light=rng.uniform(400,1000,(6,4,4,3))
    codes=rng.integers(251,256,light.shape,dtype=np.uint16)*257
    codes[:,0]=80*257
    out=render(light,codes,mode,(0,1,3))
    pieces=[render(light[i:j],codes[i:j],mode) for i,j in ((0,1),(1,3),(3,6))]
    np.testing.assert_array_equal(out,np.concatenate(pieces))
    np.testing.assert_array_equal(out[:,0],light[:,0])
    assert np.isfinite(out).all() and out.max()<=a.h.LIMIT
