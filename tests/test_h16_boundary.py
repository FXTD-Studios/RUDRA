import numpy as np
import pytest

from tools.h0.h16_boundary import a, measure, partition, endpoints


def test_direction_and_full_denominators():
    x = np.zeros((4,6))
    y = np.zeros_like(x)
    x[:,3] = [249.99,249,250,251]
    y[:,3] = [249,250,249,252]
    x[:,0] = x[:,1] = [0,0,2,3]
    y[:,0] = y[:,1] = [0,1,0,6]
    x[:,5] = y[:,5] = 1
    r = partition(x,y)
    assert {k:g["direct"] for k,g in r["groups"].items()} == {
        "below":0,"up":1,"down":2,"sustained":3}
    assert all(g["extended_cap"]==1 for g in r["groups"].values())
    assert r["without_crossing"]==pytest.approx(np.quantile([0,0,0,3],.95))
    assert r["without_sustained"]==pytest.approx(np.quantile([0,1,2,0],.95))


def test_extension_respects_guards_and_cap():
    src = np.repeat(np.array([[165,249,250,249,249,249]],np.uint8)[...,None],3,axis=-1)
    codes = np.full(src.shape,250*257,np.uint16)
    codes[0,3] = 165*257
    p = np.full(src.shape,200.)
    p[0,4] = [900,200,200]
    p[0,5] = 1100
    ref = np.full(src.shape,800.)
    out = a.oracle(p,ref,src,codes,False,extend=True)
    np.testing.assert_array_equal(out[:,[0,2,3,5]],p[:,[0,2,3,5]])
    np.testing.assert_allclose(out[:,1],800,atol=.1)
    assert 999<out[0,4,0]<=a.h.LIMIT
    data = endpoints(p,codes,src,ref,a.primary(src,ref))
    np.testing.assert_array_equal(data[0,4,4:],[0,1])


def test_motion_and_empty_support():
    src = np.full((9,16,16,3),249,np.uint8)
    codes = src.astype(np.uint16)*257
    codes[1::2] = 250*257
    p = np.full(src.shape,300.)
    ref = p.copy()
    ref[1::2] = 600
    result = measure(p,codes,src,ref)
    assert result["hard"]["motion"]==pytest.approx(1,abs=.001)
    assert result["extended"]["motion"]<.001
    assert result["attribution"]["groups"]["up"]["pairs"]==1024
    assert result["attribution"]["without_crossing"]<.001
    empty = measure(p,codes,src,p)
    assert empty["attribution"]["direct"] is None
    assert empty["attribution"]["groups"]["down"]["original"] is None
