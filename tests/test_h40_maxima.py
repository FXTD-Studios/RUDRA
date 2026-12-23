import numpy as np
import pytest
from tools.h0.h39_trace import compare, crossing
from tools.h0.h40_maxima import select,render,a


def test_signed_error_and_population():
    ref=np.array([.3,.01,-.2,.4,.01,.01])
    base=np.array([.3,.2,.25,.4,.01,.1])
    out=np.array([.1,.09,.09,.35,.2,.09])
    groups,restore=compare(ref,base,out,np.array([1,0,1,0,0,1],bool))
    assert groups["all"]["n"]==3 and groups["all"]["moving"]==2
    assert groups["agree"]["preserve"]==1 and groups["rest"]["suppress"]==1
    assert groups["retained"]["n"]==groups["introduced"]["n"]==1
    np.testing.assert_array_equal(restore["oracle"],[True,False,False,False,False,False])
    assert crossing(ref,base,out,.1)["removed"]==3


@pytest.mark.parametrize("width",[3,5])
def test_neighbour_selection(width):
    d=np.array([[.4,.3,.35,.7,.01,.02,-.6]])
    m=np.ones_like(d)
    links=m.astype(bool)
    links[0,3]=False
    out=select(d,m,m,m>0,np.ones((1,7),bool),width,links)
    np.testing.assert_allclose(out,[[.4,.09375,.35 if width==3 else .09375,.09375,.01,.0625,-.09375]])


@pytest.mark.parametrize("mode",["small","wide"])
def test_unlinked_neighbour_in_other_shot(mode):
    light=np.broadcast_to(np.array([[500.,350.],[800.,950.],[700.,600.],[800.,900.]])[:,None,:,None],(4,2,2,3)).copy()
    codes=np.full(light.shape,253*257,np.uint16)
    codes[1::2]=65535
    codes[0,:,1]=230*257
    out=render(light,codes,mode,(0,2))
    parts=[render(light[i:i+2],codes[i:i+2],mode) for i in (0,2)]
    np.testing.assert_array_equal(out,np.concatenate(parts))
    assert out.max()<=a.h.LIMIT
