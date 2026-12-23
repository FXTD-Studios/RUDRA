from itertools import product

import numpy as np

from tools.h0.h24_intervals import bounds, solve


def test_chain_joint_conflict_and_internal_error():
    lo = np.zeros((4,1))
    hi = np.ones_like(lo)
    link = np.array([[False],[True],[False]])
    motion = np.ones_like(link)
    gain,info = solve(lo,hi,link,motion,np.ones((3,1)),.1,lo)
    assert info["internal"]==1 and info["joint"]==1
    assert info["impossible"]==0 and info["minimum"]==2
    assert gain[1,0]==gain[2,0]


def test_two_sided_direction_and_peak():
    p = np.repeat(np.array([200.,400.,800.,900.])[:,None,None],3,axis=2)
    active = np.array([0,1,1,0],bool)[:,None]
    link = np.array([0,1,0],bool)[:,None]
    lo,hi = bounds(p,active,link,True,True)
    np.testing.assert_allclose(lo[:,0],[0,-.9,-.9,0],atol=1e-6)
    np.testing.assert_allclose(hi[1:3],.9*np.log2(900/800),atol=1e-6)
    _,cap = bounds(p,active,link,True,False)
    np.testing.assert_allclose(cap[1:3],np.log2(1.25))


def test_minimum_matches_exhaustive_integer_chains():
    # Integral difference bounds have an integral feasible point whenever feasible.
    rng = np.random.default_rng(24)
    candidates = np.array(list(product(range(-1,2),repeat=5)))
    for _ in range(100):
        link = rng.random(4)<.25
        motion = rng.random(4)<.8
        motion[0] = True
        need = rng.integers(-3,4,4)
        limit = rng.integers(0,2)
        active = rng.random(5)<.8
        for i in np.flatnonzero(link):
            active[i+1] = active[i]
        hi = active.astype(float)
        feasible = candidates[(abs(candidates)<=hi).all(1)]
        diff = np.diff(feasible,axis=1)
        diff = diff[(diff[:,link]==0).all(1)]
        best = np.sum((abs(diff-need)>limit)&motion,axis=1).min()
        _,result = solve(-hi[:,None],hi[:,None],link[:,None],motion[:,None],
                         need[:,None],limit,hi[:,None])
        assert result["minimum"]==best
