import numpy as np
import pytest
from tools.h0.h37_agreement import witness,render,a


def test_consensus_and_strong_transition():
    codes=np.full((2,3,3,3),254*257,np.uint16)
    codes[1]=65535
    codes[0,1,1]=65535
    codes[1,1,1]=254*257
    codes[0,0,0]=253*257
    codes[1,0,0]=254*257
    y=codes.astype(np.int32)@np.array([2126,7152,722],np.int32)
    mask=np.ones((3,3),bool)
    delta=np.full((1,9),.02)
    delta[0,1]=.6
    delta[0,2]=-.02
    for mode in ("agree","retain"):
        steps=witness(codes,y,mask,mode)(delta)
        assert steps[0,0]==steps[0,4]==.02
        assert steps[0,2]==-.02
        assert steps[0,1]==(.6 if mode=="retain" else .09375)
        assert steps[0,7]==.08


@pytest.mark.parametrize("mode",["agree","retain"])
def test_cut_and_cap(mode):
    light=np.broadcast_to(np.array([a.h.LIMIT,250.,320.,900.])[:,None,None,None],(4,3,3,3)).copy()
    codes=np.full(light.shape,254*257,np.uint16)
    codes[::2]=65535
    out=render(light,codes,mode,(0,2))
    expected=np.concatenate([render(light[i:i+2],codes[i:i+2],mode) for i in (0,2)])
    np.testing.assert_array_equal(out,expected)
    assert out.max()<=a.h.LIMIT
