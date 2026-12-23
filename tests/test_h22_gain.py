import numpy as np
from tools.h0.h22_gain import attenuate, classify, prior


def test_disjoint_direction_and_gain_categories():
    ref = np.array([1.,-1.,1.,-1.,1.,.05,1.])
    shipped = np.array([.1,.1,.1,-1.,.1,.05,1.])
    out = np.array([-.5,-1.3,.4,-1.,0.,-.5,1.05])
    x = classify(ref,shipped,out)
    assert x["reversal"]==x["new_reversal"]==x["fixed_reversal"]==1
    assert x["overshoot"]==1 and x["undershoot"]==2 and x["within"]==2
    assert x["stable_error"]==1
    assert sum(x[k] for k in ("opposing","past","partial","zero","no_need"))==len(ref)


def test_boundary_propagates_only_along_same_run():
    enabled = np.array([1,1,1,1,0,1,1,1,1],bool)[:,None]
    linked = np.array([1,0,1,0,0,1,1,0],bool)[:,None]
    gain = np.full(enabled.shape,4.)
    result = attenuate("half",linked,enabled,gain,(0,))
    assert result.ravel().tolist()==[4,4,2,2,4,2,2,2,4]
    np.testing.assert_array_equal(attenuate("luma",linked,enabled,gain,(0,)),gain)
    np.testing.assert_array_equal(attenuate("half",linked,enabled,gain,(0,4,5)),gain)


def test_render_uses_half_stops_and_preserves_protected_samples():
    p = np.full((3,1,1,3),400.)
    ref = p.copy()
    ref[0] = 100.
    ref[2] = 1600.
    src = np.full(p.shape,240,np.uint8)
    src[1] = 250
    codes = src.astype(np.uint16)*257
    links = np.zeros((2,1,1),bool)
    result = prior.render(p,codes,src,ref,link_sets=dict(luma=links,half=links),gain_rule=attenuate)
    np.testing.assert_allclose(result["half"][:,0,0,0],[200,400,np.sqrt(400*1000)],atol=.1)
    np.testing.assert_array_equal(result["half"][1],p[1])


def test_signed_negative_target_and_zero_change():
    x = classify(np.array([-1.,-1.,-1.,0.]),np.array([0.,0.,0.,0.]),np.array([-1.2,0.,.2,.3]))
    assert x["undershoot"]==x["overshoot"]==x["reversal"]==x["stable_error"]==1
    assert x["opposing"]==x["past"]==x["zero"]==x["no_need"]==1
