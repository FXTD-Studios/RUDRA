import numpy as np
from tools.h0.h30_temporal import ARMS, render, h23, solve, envelope


def test_envelope_matches_brute_force():
    rng=np.random.default_rng(30)
    x=rng.normal(size=(9,20))
    step=rng.uniform(size=(8,20))
    together=rng.random((8,20))>.25
    for lower in (True,False):
        got=envelope(x,step,together,lower)
        for i in range(9):
            for c in range(20):
                possible=[]
                for j in range(9):
                    s=slice(min(i,j),max(i,j))
                    if together[s,c].all():
                        possible.append(x[j,c]+(-1 if lower else 1)*step[s,c].sum())
                np.testing.assert_allclose(got[i,c],(max if lower else min)(possible))


def test_gain_limits_links_and_infeasible_request():
    valid=np.ones((4,2),bool)
    links=np.zeros((3,2),bool)
    links[0]=True
    need=np.array([[4.,4.],[.25,3.],[.5,3.]])
    hi=np.ones((4,2))
    result,=solve(-hi,hi,valid,links,need,[np.zeros_like(hi)])
    np.testing.assert_allclose(result[0],result[1])
    assert np.max(abs(np.diff(result[:,0])[1:]-need[1:,0]))<=1/16+1e-9
    np.testing.assert_allclose(result[:,1],[-1,-1,0,1],atol=1e-9)


def test_disabled_gap():
    v=np.array([[True],[False],[True]])
    hi=v.astype(float)
    out,=solve(-hi,hi,v,np.zeros((2,1),bool),np.ones((2,1)),[hi])
    np.testing.assert_array_equal(out,hi)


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

