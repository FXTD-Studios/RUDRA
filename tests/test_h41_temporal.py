import numpy as np
import pytest
from tools.h0.h41_temporal import render,reduce_peaks,a


def test_peak_competition_is_not_recursive():
    values=np.array([[5.,1.],[2.,3.],[1.,6.],[4.,2.]])
    np.testing.assert_array_equal(reduce_peaks(values,"adjacent"),[[5,3],[5,6],[4,6],[4,6]])
    np.testing.assert_array_equal(reduce_peaks(values,"shot"),[[5,6]]*4)


@pytest.mark.parametrize("mode",["shot","adjacent"])
def test_temporal_peak_reset(mode):
    light=np.broadcast_to(np.array([400.,480.,410.,900.,620.])[:,None,None,None],(5,2,2,3)).copy()
    codes=np.full(light.shape,253*257,np.uint16)
    codes[1::2]=65535
    out=render(light,codes,mode,(0,2,4))
    np.testing.assert_array_equal(out,np.concatenate([render(light[i:i+2],codes[i:i+2],mode)
                                                     for i in (0,2,4)]))
    np.testing.assert_array_equal(out[:2],light[:2])
    np.testing.assert_array_equal(out[-1],light[-1])
    assert out.max()<=a.h.LIMIT
    with pytest.raises(ValueError):
        render(light,codes,mode,(0,5))
