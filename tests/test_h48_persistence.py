from tools.h0 import h48_persistence as model
import numpy as np


def test_adjacent_support_requires_direction_and_link():
    take = np.array([[True,True,False,True]])
    direction = np.array([[1,0,-1],[0,1,1],[-1,1,0]])
    np.testing.assert_array_equal(model.persistent(direction,take,False),
                                  [[0,0,0],[0,1,0],[0,1,0]])
    np.testing.assert_array_equal(model.persistent(direction,take,True),
                                  [[1,0,0],[0,1,0],[0,1,0]])
    delta = np.full((2,1),.04)
    base = np.full_like(delta,.0625)
    local = np.full_like(delta,2.)
    mean = local/2
    bright = local>0
    for mode in ("same","near"):
        args = delta,base,local,mean,bright,take[:,:1]
        np.testing.assert_array_equal(model.guard(*args,np.array([[True],[False]]),mode),base)
        assert (model.guard(*args,bright,mode)>base).all()


def test_cuts_are_independent():
    rng = np.random.default_rng(48)
    pixels = rng.uniform(100,990,(8,4,4,3))
    codes = rng.integers(251,256,pixels.shape,dtype=np.uint16)*257
    for mode in ("same","near"):
        expected = np.concatenate([model.render(pixels[i:j],codes[i:j],mode)
                                   for i,j in [(0,3),(3,4),(4,8)]])
        np.testing.assert_array_equal(model.render(pixels,codes,mode,(0,3,4)),expected)
