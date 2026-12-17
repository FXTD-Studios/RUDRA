import numpy as np
import pytest

from tools.h0.h10_aces import continuous, weight, crosses, subset, h
from tools.h0.h10_report import effects, motion, summarize
from tools.h0.h10_sampling import support, summary
from tools.h0.h10_distance import distances


def rgb(codes):
    return np.repeat(np.array([codes],np.uint16)[...,None],3,axis=2)*257


def test_gate_knee_and_fade():
    c = rgb([165,167,180,220,230,240,249,250,255])
    w = weight(c)[0]
    assert np.allclose(w[[0,1,7,8]],0)
    assert 0<w[2]<w[3] and 0<w[6]<w[5]<w[4]
    assert w[3]==w[4]==1 and w[5]==pytest.approx(.5)
    out = continuous(np.full(c.shape,400.),c,np.full((3,65536),30.))
    assert np.all(out[:,[0,1,7,8]]==400.)
    assert np.all(out[:,3]==h.LIMIT)


def test_luma_protects_chroma_spike_and_keeps_neutral():
    c = rgb([140,220])
    c[0,0,0] = 200*257
    src = np.array([[[165]*3,[220]*3]],np.uint8)
    s = support(src,c,np.array([[False,True]]))
    assert s["original"] == dict(risk=1,active=1)
    assert s["continuous"] == dict(risk=0,active=1)


def test_motion_crosses_both_directions_and_exact_boundary():
    a = np.array([165,166,249,250,249,166,150])*257
    b = np.array([166,165,250,249,249,200,255])*257
    expected = [True,True,True,True,False,False,True]
    np.testing.assert_array_equal(crosses(a,b),expected)
    np.testing.assert_array_equal(crosses(b,a),expected)
    assert subset(np.full(999,.10)) == dict(n=999,tail=0,p95=None)
    assert subset(np.full(1000,.11)) == dict(n=1000,tail=1000,p95=.11)


def test_size_of_upward_crossing_uses_signed_delta():
    src = np.full((1,5,3),165,np.uint8)
    c = rgb([164,166,167,168,250])
    risk,counts = distances(src,c)
    np.testing.assert_array_equal(risk,[[False,True,True,True,False]])
    assert counts == dict(total=3,small=1,middle=1,large=1,maximum=3.)


def test_sampling_rejects_luma_mismatch():
    s = {key:dict(risk=0,active=5) for key in ("continuous","original")}
    row = dict(matched=True,equal_luma=True,n=10,yuv420p=s,yuv444p=s)
    assert summary([row])["continuous"]["yuv420p"]["passed"]
    assert not summary([dict(row,equal_luma=False)])["continuous"]["yuv444p"]["passed"]


def test_factorial_effects_average_repeated_views():
    def arm(error):
        return dict(picture=dict(primary=dict(mae_median=error),contrast_error_p95_stops=.1,
                    median_itp_hue_degrees=5.,median_colour_only_de_itp=3.,
                    raw_pu={key:dict(db=30.) for key in ("-3","0","3")}))
    def row(scene,v):
        return dict(scene=scene,version=arm(v),exposure=arm(1.),grade=arm(1.5),metadata=arm(.5))
    result = effects([row("a",2.),row("a",4.),row("b",1.)])
    assert result["exposure"]["mean"]==pytest.approx(1.)
    assert result["grade"]["mean"]==pytest.approx(.5)
    assert result["interaction"]["mean"]==pytest.approx(0.)
    with pytest.raises(ValueError):
        summarize([],{})


def test_motion_share_uses_tail_counts():
    parts = dict(crossing=dict(n=20,tail=8),other=dict(n=5000,tail=2))
    row = dict(partition={k:parts for k in ("shipped","metadata","continuous")})
    assert motion([row])["metadata"]["share"]==.8
    assert motion([row])["metadata"]["majority"]
