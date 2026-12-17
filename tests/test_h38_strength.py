import numpy as np
import pytest
from tools.h0.h38_strength import a, shape, render


@pytest.mark.parametrize("mode",["soft","adaptive"])
def test_step_regimes(mode):
    x=np.array([0,.005,-.02,.02,.02,.02,.08,.5,-.501])
    mean=np.array([2,.5,-.5,-1,2,2,.8,1,0])
    bright=np.ones(9,bool)
    bright[5]=False
    expected=[0,.03,-.0625,.02,.09375 if mode=="adaptive" else .0625,.02,.08,.09375,-.501]
    np.testing.assert_allclose(shape(x,mean,bright,mode),expected)
    np.testing.assert_allclose(shape(-x,-mean,bright,mode),-np.array(expected))


@pytest.mark.parametrize("mode",["soft","adaptive"])
def test_cut_and_headroom(mode):
    light=np.broadcast_to(np.array([500.,510.,a.h.LIMIT,210.,221.])[:,None,None,None],(5,3,3,3)).copy()
    codes=np.full(light.shape,254*257,np.uint16)
    codes[1::2]=65535
    out=render(light,codes,mode,(0,2))
    expected=np.concatenate([render(light[i:j],codes[i:j],mode) for i,j in ((0,2),(2,5))])
    np.testing.assert_array_equal(out,expected)
    assert out.max()<=a.h.LIMIT
    assert out[1,0,0,0]/out[0,0,0,0]>1.02
