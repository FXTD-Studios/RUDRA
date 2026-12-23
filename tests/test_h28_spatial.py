import numpy as np

from tools.h0.h28_spatial import ARMS, blend, h21, h23, render, support


def codes(x):
    return np.repeat(np.array(x,dtype=np.uint16)[...,None],3,axis=-1)*257


def test_border_denominator_and_threshold():
    c = codes([[[200,202,205],[200,205,205]]])
    w,_ = support(c)
    np.testing.assert_allclose(w[0],[[1,1/3,1/2],[1/2,1/3,1]])
    assert support(codes([[[0]]]))[0].item()==.5


def test_run_average_and_cut_reset():
    c = codes([[[220,220]],[[220,240]],[[220,240]]])
    w,links = support(c,(0,2))
    np.testing.assert_allclose(w[:,:,0].ravel(),[.5,.5,0])
    np.testing.assert_array_equal(links,h21.prev.link_sets(c//257,c,(0,2))["luma"])


def test_uniform_is_log_midpoint():
    full = np.array([.25,2.,4.])
    base = np.array([1.,.5,1.])
    w = np.array([0.,.2,1.])
    lo = blend(full,base,w*.5)
    hi = blend(full,base,(1-w)*.5)
    np.testing.assert_allclose(np.sqrt(lo*hi),blend(full,base,.25))


def test_render_guards_and_shot_isolation():
    rng = np.random.default_rng(28)
    frames = rng.integers(190,256,(9,8,7,3),dtype=np.uint8)
    frames[:,0] = 165
    light = rng.uniform(1,999,frames.shape)
    arrays = light,frames.astype(np.uint16)*257,frames,rng.uniform(1,2500,frames.shape)
    outputs,enabled,_ = render(arrays,(0,4))
    switches = enabled[1:] ^ enabled[:-1]
    switches[3] = False
    pieces = [render(tuple(x[i:j] for x in arrays))[0] for i,j in ((0,4),(4,9))]
    for k in ARMS[1:]:
        x = outputs[k]
        np.testing.assert_array_equal(x,np.concatenate([v[k] for v in pieces]))
        np.testing.assert_array_equal(x[~enabled],light[~enabled])
        np.testing.assert_array_equal(np.sign(np.diff(h23.log_y(x),axis=0))[switches],
                                      np.sign(np.diff(h23.log_y(light),axis=0))[switches])
        assert x.max()<=h23.a.h.LIMIT
