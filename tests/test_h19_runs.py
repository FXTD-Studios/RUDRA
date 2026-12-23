import numpy as np
import pytest

from tools.h0.h19_runs import ARMS, a, links, render, runs


def rgb(values,dtype=float):
    return np.repeat(np.asarray(values,dtype=dtype)[:,None,None,None],3,axis=-1)


def test_chained_runs_respect_edges_and_unsigned_subtraction():
    frames = rgb([251,249,247,244,246,1],np.uint8)
    np.testing.assert_array_equal(links(frames,2,(0,)).ravel(),[1,1,0,1,0])
    np.testing.assert_array_equal(links(frames.astype(np.uint16)*257,514,(0,2)).ravel(),
                                  [1,0,0,1,0])
    with pytest.raises(ValueError):
        links(frames,2,(6,))


def test_backward_veto_and_cut_isolation():
    p = rgb([200]*4)
    frames = rgb([248,249,250,251],np.uint8)
    codes = frames.astype(np.uint16)*257
    ref = rgb([400]*4)
    full = render(p,codes,frames,ref)
    split = render(p,codes,frames,ref,cuts=(0,2))
    for arm in ARMS:
        np.testing.assert_array_equal(full[arm],p)
        np.testing.assert_allclose(split[arm][:2],400,atol=.1)
        np.testing.assert_array_equal(split[arm][2:],p[2:])


def test_shared_gain_and_strictest_cap():
    connected = np.array([[True],[True],[False]])
    valid = np.ones((4,1),bool)
    ev = np.array([[1.],[2.],[0.],[-2.]])
    bound = np.array([[4.],[4.],[1.25],[1.]])
    enabled,gain = runs(connected,valid,ev,bound)
    assert enabled.all()
    np.testing.assert_allclose(gain.ravel(),[1.25,1.25,1.25,.25])


def test_original_and_decoded_link_disagreement():
    p = rgb([200,200])
    src = rgb([220,220],np.uint8)
    codes = rgb([220,225],np.uint16)*257
    ref = rgb([200,800])
    out = render(p,codes,src,ref)
    np.testing.assert_allclose(out["shared"],400,atol=.1)
    np.testing.assert_allclose(out["decoded"],ref,atol=.1)
    np.testing.assert_array_equal(out["run"],out["decoded"])


def test_cut_output_equals_independent_shots_and_protected_pixels():
    rng = np.random.default_rng(19)
    p = rng.uniform(1,990,(9,6,7,3))
    ref = rng.uniform(0,2000,p.shape)
    src = np.full(p.shape,220,np.uint8)
    src[:,0] = 165
    codes = src.astype(np.uint16)*257
    inputs = (p,codes,src,ref)
    out = render(*inputs,cuts=(0,3,5))
    shots = [render(*(x[start:end] for x in inputs)) for start,end in ((0,3),(3,5),(5,9))]
    for arm in ARMS:
        np.testing.assert_array_equal(out[arm],np.concatenate([s[arm] for s in shots]))
        np.testing.assert_array_equal(out[arm][:,0],p[:,0])
        assert out[arm].max()<=a.h.LIMIT
