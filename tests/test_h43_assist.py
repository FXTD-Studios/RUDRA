import numpy as np
import pytest
from tools.h0.h42_error import groups,describe
from tools.h0.h43_assist import adjust,render,a


def test_error_partition_and_change():
    ref=np.array([.3,-.3,.2,-.2,.25])
    before=ref.copy()
    after=np.array([-.1,-.2,0.,-.5,.25])
    parts=groups(ref,before,after)
    np.testing.assert_array_equal(sum(x.astype(int) for x in parts.values()),np.ones(5))
    assert [int(m.sum()) for m in parts.values()]==[1,2,1,1]
    assert describe(ref,before,after,parts["reverse"])["after"]==pytest.approx(.4)


@pytest.mark.parametrize("mode",["reinforce","damp"])
def test_adjustment_is_bounded(mode):
    delta=np.array([.005,.015,-.06,.25,-.02,.02,0.,.04,.02])
    local=np.ones_like(delta)
    mean=local.copy()
    mean[-1]=-.6
    bright=np.ones(len(delta),bool)
    bright[-2]=False
    out=adjust(delta,delta,local,mean,bright,mode)
    expected=[.005+1/128,.015+1/128,-.06,.25,-.02,.02+1/32,0.,.04,.02]
    if mode=="damp":
        expected[2]+=1/32
        expected[4]=0.
    np.testing.assert_allclose(out,expected)
    assert (out*delta>=0).all()


@pytest.mark.parametrize("mode",["reinforce","damp"])
def test_cut_isolation_and_protected_values(mode):
    rng=np.random.default_rng(43)
    light=rng.uniform(100,900,(8,6,6,3))
    codes=rng.integers(251,256,light.shape,dtype=np.uint16)*257
    codes[:,0]=100*257
    out=render(light,codes,mode,(0,3,7))
    np.testing.assert_array_equal(out,np.concatenate([render(light[i:j],codes[i:j],mode)
        for i,j in ((0,3),(3,7),(7,8))]))
    np.testing.assert_array_equal(out[:,0],light[:,0])
    assert out.max()<=a.h.LIMIT
