import numpy as np
import pytest

from tools.h0.h21_switch import classify, probe, prior


def test_probe_threshold_and_cut():
    codes = np.full((4,3,3,3),240*257,np.uint16)
    linked = np.zeros((3,3,3),bool)
    linked[:,0,:] = True
    linked[:,1,0] = True
    linked[1:,1,2] = True
    result,bright = probe(codes,linked,cuts=(0,3))
    assert result[:,1,1].tolist()==[False,True,False]
    assert not result[2].any() and not bright[2].any()
    assert not result[:,2,0].any()
    codes[2,1,1] -= 1
    assert not probe(codes,linked)[0][1,1,1]


def test_probe_no_cascade():
    codes = np.full((2,3,4,3),65535,np.uint16)
    linked = np.array([[[1,1,1,0],[1,0,0,1],[1,0,1,0]]],bool)
    updated,_ = probe(codes,linked)
    assert updated[0,1,1] and not updated[0,1,2]
    assert not linked[0,1,1]


def test_signed_changes_and_disjoint_classes():
    changes = dict(ref=np.array([0.,-.2,0.,.2]),luma=np.array([.5,.2,0.,.2]),
                   shipped=np.array([0.,-.2,0.,.2]),local=np.array([0.,-.2,0.,.2]))
    broken = np.array([True,True,False,True])
    switch = np.array([True,True,False,False])
    result = classify(changes,broken,switch,switch)
    assert sum(g["pairs"] for g in result.values())==4
    assert result["switch_stable"]["new_error"]==1
    assert result["switch_moving"]["selected_error"]==1
    assert result["broken_moving"]["error"]==0
    with pytest.raises(ValueError):
        classify(changes,~broken,switch,switch)


def test_activity_includes_unit_gain():
    p = np.full((2,1,1,3),300.)
    frames = np.full(p.shape,220,np.uint8)
    frames[1] = 250
    active = {}
    out = prior.render(p,frames.astype(np.uint16)*257,frames,p,
                       link_sets={"luma":np.zeros((1,1,1),bool)},activity=active)
    np.testing.assert_array_equal(out["luma"],p)
    assert active["luma"].ravel().tolist()==[True,False]
