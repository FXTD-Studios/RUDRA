import numpy as np
import pytest

from tools.h0.h27_tradeoff import transitions,incident
from tools.h0.h27_report import group


def test_threshold_and_direction():
    before=np.array([.10,.10,-.11,.11])
    after=np.array([-.10,-.11,.10,-.11])
    np.testing.assert_array_equal(transitions(before,after),[0,1,2,3])


def test_local_spatial_support_and_middle_score():
    base=np.zeros((5,2,2))
    base[:,0,0]=1
    new=base.copy()
    new[1,0,0]=.25
    new[2,0,0]=2
    change=new!=base
    mask=np.zeros((4,2,2),bool)
    mask[:,0,0]=True
    use=np.ones_like(base,bool)
    labels,scores=incident([base,new],use,change,mask)
    np.testing.assert_array_equal(labels,[1,2,2,0])
    assert scores==[1.,1.]
    use[:,0,0]=False
    labels,scores=incident([base,new],use,change,mask)
    assert not labels.any()
    assert scores==[0.,0.]


def test_spatial_deadband_and_orientation():
    old=np.zeros((5,1,2))
    new=old.copy()
    new[1,0,1]=.0005
    mask=np.zeros((4,1,2),bool)
    mask[0,0,1]=True
    for axis in (1,2):
        def rot(x):
            return np.swapaxes(x,axis,1)
        labels,_=incident([rot(old),rot(new)],rot(np.ones_like(old,bool)),rot(old!=new),rot(mask))
        assert labels.tolist()==[3]


def test_endpoint_binning_ignores_unchanged_distance():
    x=dict(changed=np.array([1,2,3]),left=np.array([0,2,3]),right=np.array([1,0,2]),
           active=np.array([3,3,3]),step=np.array([.125,-.125,0.]),
           spatial=np.array([0,1,2]),all_edges=np.array([1,1,2]),
           motion=np.array([True,False,False]),moving=np.array([True]*3))
    result=group(x,np.array([True]*3))
    assert result["nearest"]=={"1":1,"2":2}
    assert result["eighth"]==2
    assert sum(result["primary"].values())==3
