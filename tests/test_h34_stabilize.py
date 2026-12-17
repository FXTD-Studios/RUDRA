import numpy as np
from tools.h0.h34_stabilize import center,stabilize,a
from tools.h0.h33_motion import split


def test_signed_steps_center_and_disconnection():
    log=np.array([[1.,2.,2.04,1.,1.5]]).T
    links=np.array([[True,True,False,True]]).T
    offset=center(log,np.full_like(log,4),links)
    np.testing.assert_allclose(np.diff((offset+log).ravel()),[.09,.04,-1.04+(.91/3)+.205,.09])
    np.testing.assert_allclose(offset[:3].sum(),0.,atol=1e-12)
    np.testing.assert_allclose(offset[3:].sum(),0.,atol=1e-12)


def test_cut_isolation_peak_and_ineligible_pixels():
    light=np.broadcast_to(np.array([300.,999.,200.,10.])[:,None,None,None],(4,2,2,3)).copy()
    codes=np.full(light.shape,250*257,np.uint16)
    codes[:,0,0]=100*257
    out=stabilize(light,codes,224,(0,2))
    np.testing.assert_array_equal(out,np.concatenate([stabilize(x,y,224)
        for x,y in zip(np.split(light,2),np.split(codes,2))]))
    np.testing.assert_array_equal(out[:,0,0],light[:,0,0])
    assert out.max()<=a.h.LIMIT and out[0,1,1,0]>300
    assert out[1,1,1,0]>out[0,1,1,0]
    np.testing.assert_array_equal(stabilize(light[:1],codes[:1],224),light[:1])


def test_peak_constraint():
    log=np.array([0.,2.,1.])
    cap=np.array([0.,0.,0.])
    x=center(log,cap,np.ones(2,bool))
    assert x.max()<=1e-12
    np.testing.assert_allclose(np.diff(log+x),[.09,-.09])


def test_reference_split():
    truth=np.repeat(np.array([[1.,2.,1.],[1.,4.,0.]])[...,None],3,axis=-1)
    result=split(truth,np.ones((1,3),bool),np.ones(3),np.ones(3,bool),
                 np.array([True,False,False]),np.sum)
    assert result["fixed"]==dict(stable=1,moving=1,unknown=1)
    assert result["individual"]["stable"]==1 and result["retained"]==2


def test_rounded_peak_is_eligible_without_relaxing_output_limit():
    light=np.broadcast_to(np.array([a.h.LIMIT,500.])[:,None,None,None],(2,1,1,3)).copy()
    codes=np.full(light.shape,65535,np.uint16)
    np.testing.assert_array_equal(stabilize(light,codes,240),light)
    out=stabilize(light,codes,240,rounded=True)
    assert out.max()<=a.h.LIMIT
    assert 0<np.log2(out[0,0,0,0]/out[1,0,0,0])<.1
    light[0]+=1
    np.testing.assert_array_equal(stabilize(light,codes,240,rounded=True),light)


def test_disconnected_rounded_peaks_remain_exact():
    light=np.broadcast_to(np.array([a.h.LIMIT,500.,800.])[:,None,None,None],(3,1,1,3)).copy()
    codes=np.full(light.shape,65535,np.uint16)
    out=stabilize(light,codes,240,(0,1),rounded=True)
    np.testing.assert_array_equal(light[0],out[0])
    assert out[1,0,0,0]>500.
