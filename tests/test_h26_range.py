import numpy as np

from tools.h0.h26_range import ARMS, distance, h23, render, shorten


def test_distance_is_per_run_bidirectional_and_stops_at_disabled():
    seed = np.array([0,1,0,0,0,0,0,0,1],bool)[:,None]
    active = np.ones_like(seed)
    active[4] = False
    links = np.array([1,0,0,0,0,0,1,0],bool)[:,None]
    np.testing.assert_array_equal(distance(seed,active,links).ravel(),[0,0,1,2,9,2,1,1,0])


def test_exact_offset_decay_and_single_hop():
    light = np.full((6,1,1,3),300.)
    active = np.ones((6,1,1),bool)
    active[0] = False
    gain = np.full(active.shape,.5)
    full = np.ones_like(gain)
    links = np.array([0,0,1,0,0],bool)[:,None,None]
    near,fade = shorten(light,links,active,gain,full,(0,))
    np.testing.assert_allclose(near[active],[1,1,1,.5,.5])
    np.testing.assert_allclose(np.log2(fade[active]),[0,-.125,-.125,-.25,-.375])


def test_no_cross_cut_propagation():
    light = np.full((5,1,1,3),300.)
    active = np.ones((5,1,1),bool)
    active[0] = False
    gain = np.full(active.shape,2.)
    full = np.ones_like(gain)
    links = np.zeros((4,1,1),bool)
    near,fade = shorten(light,links,active,gain,full,(0,2))
    for x in (near,fade):
        np.testing.assert_array_equal(x[2:],gain[2:])


def test_peak_protection_and_sign_in_both_directions():
    rng = np.random.default_rng(26)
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
