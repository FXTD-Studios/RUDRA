import numpy as np
from tools.h0.h31_anchor import anchor, render, ARMS, h23


def test_anchor_stops_at_cut_or_disabled_sample():
    active=np.ones((7,2),bool)
    active[4,0]=False
    gain=np.ones(active.shape)
    edge=gain.copy()
    edge[3]=2.
    target,limited=anchor(gain,edge,gain*.75,gain*2.,active,(0,2))
    np.testing.assert_array_equal(target[:,0],[1,1,.75,.75,1,1,1])
    np.testing.assert_array_equal(target[:,1],[1,1,.75,.75,.75,.75,.75])
    np.testing.assert_allclose(np.log2(limited/target),1/32)


def test_threshold_is_strict():
    gain=np.ones((2,1))
    edge=np.exp2([[0.],[.125]])
    target,limited=anchor(gain,edge,gain*.5,gain*.5,gain>0,(0,))
    np.testing.assert_array_equal(target,edge)
    np.testing.assert_allclose(np.log2(limited/target),-1/32)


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

