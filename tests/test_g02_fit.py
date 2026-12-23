import numpy as np
import pytest

from tools.t3.anchored_toe import control, correct, lift, ShadowHistory
from tools.t3.fit_audit import decomposition, frame_scores
from tools.t3.shadow_fir import LUT


def test_decomposition_distinguishes_fit_and_picture():
    assert decomposition(40.,39.95,32.)["fit_driven"]
    assert not decomposition(40.,39.85,32.)["fit_driven"]
    assert not decomposition(40.,39.,45.)["fit_driven"]
    for x in (32.,41.):
        r = decomposition(40.,39.3,x)
        assert r["total"] == pytest.approx(r["fit"]+r["pixel"])


def test_fixed_gain_unmodified_region_and_fit_support():
    x = np.linspace(.1, 40, 100).reshape(10,10)
    a = np.repeat(x[...,None],3,axis=2)
    b = a.copy()
    b[:2] *= 2
    peak = np.full_like(x,160)
    peak[:2] = 20
    src = np.full_like(a,80,dtype=np.uint8)
    ref = (a+.3)/150
    result = frame_scores(a,b,ref,src,peak)
    for k in ("pu_-3ev","pu_+3ev"):
        assert result[k]["unchanged"] == result[k]["high"] == 0
    with pytest.raises(ValueError, match="Fit missing"):
        frame_scores(a,b,ref,src*0,peak)


def test_static_control_detects_pulse_and_lacks_support():
    from tools.t3.anchor_static import chart, CODES, patch, stats

    for j, code in enumerate(CODES):
        for i in (0, 24, 47):
            assert np.all(chart(i)[patch(j)] == code)
    assert chart(0)[300,320,0] != chart(24)[300,320,0]
    sample = np.ones((10, 16, 16))
    assert stats(sample)["passed"]
    assert not stats(sample[:, :2, :2])["passed"]
    sample[4] *= 2**.12
    assert not stats(sample)["passed"]
    sample[4] = 0
    with pytest.raises(ValueError):
        stats(sample)


def test_lift_preserves_colour_ramp_and_cap():
    assert control()
    rgb = np.tile([.1,.2,.3], (1,5,1))
    peak = np.array([[0.,2.,20.,40.,255.]])
    np.testing.assert_allclose(lift(rgb,peak), rgb*np.array([1.,4.,2**1.4,1.,1.])[:,None])


def test_protected_pixels_unchanged_with_active_history():
    codes = np.repeat(np.array([0,20,40,63,64,128],np.uint16)[None,:,None]*257,3,axis=2)
    a = LUT[np.full(codes.shape, 12000)]
    b = LUT[np.full(codes.shape, 12100)]
    h = ShadowHistory()
    correct(a,codes,h,True)
    out = correct(b,codes,h,False)
    protected = [0,2,3,4,5]
    np.testing.assert_array_equal(out[:,protected], b[:,protected])
    assert np.all(out[:,1] > b[:,1])
    reset = correct(b,codes,h,True)
    np.testing.assert_array_equal(reset,correct(b,codes,ShadowHistory(),False))
