from itertools import permutations

import numpy as np
import pytest

from tools.h0.h12_motion import endpoint,decompose,product_split,describe,FACTORS
from tools.h0.h12_report import decision
from tools.h0.h12_ramp import inspect
from tools.h0.h13_bounded import tent,adjust


def test_equal_order_split_agrees_with_all_24_orders():
    rng = np.random.default_rng(1213)
    a,b = rng.random((2,4,30))
    a[3,:8] = 0
    expected = np.zeros_like(a)
    for order in permutations(range(4)):
        value = a.copy()
        for k in order:
            before = value.prod(axis=0)
            value[k] = b[k]
            expected[k] += (value.prod(axis=0)-before)/24
    np.testing.assert_allclose(product_split(a,b),expected,atol=1e-14)
    np.testing.assert_allclose(product_split(b,a),-expected,atol=1e-14)


def point(value,code,gain=1.):
    rgb = np.full((1,3),value,dtype=float)
    codes = np.full((1,3),code*257,dtype=np.uint16)
    return endpoint(rgb,codes,np.array([np.log2(value)]),np.full((3,65536),3.),gain)


def test_known_weight_change_isolated():
    r = decompose(point(200,150),point(200,220))
    assert r["known_weight"][0]==pytest.approx(1.)
    assert r["known_gain"][0]==r["known_cap"][0]==0.
    assert r["known_closure"][0]<1e-9
    assert sum(r["known_"+k][0] for k in FACTORS)==pytest.approx(1.)
    result = describe(r,"known")
    assert result["new"]==1 and result["components"]["weight"]["rescued"]==1


def test_peak_clip_separate_from_change_in_weight():
    r = decompose(point(300,220),point(800,220))
    assert r["known_weight"][0]==0.
    assert r["known_cap"][0]==pytest.approx(np.log2(1000/1600))
    assert r["known_closure"][0]<1e-9
    assert describe(r,"known")["components"]["cap"]["rescued"]==1


def test_no_gain_is_identity_for_repeated_sources():
    r = decompose(point(400,150,None),point(300,220,None))
    np.testing.assert_array_equal(r["known"],r["shipped"])
    assert describe(r,"known")["new"]==0


def test_majority_requires_event_and_clip_support():
    d = dict(components=dict(weight=dict(rescued=7,majority_clips=2),
                             cap=dict(rescued=2),rounding=dict(rescued=1)),
             new=10,clips_with_new=3)
    assert decision(d)
    assert not decision(dict(d,new=14))
    assert not decision(dict(d,clips_with_new=4))
    d["components"]["cap"]["rescued"]=7
    assert not decision(d)


@pytest.mark.parametrize("g",[-2.,-.2,0.,.2,2.])
def test_tent_is_continuous_bounded_and_monotone_before_guards(g):
    y = np.geomspace(.005,1500,32768)
    shift = tent(y,g)
    assert np.all(shift[(y<=100)|(y>=600)]==0.)
    assert np.max(abs(shift))<=abs(g)
    slope = np.diff(np.log2(y)+shift)/np.diff(np.log2(y))
    assert slope.min()>=.5-1e-9 and slope.max()<=1.5+1e-9


def test_protected_codes_and_ramp_reversal_detector():
    codes = np.repeat(np.arange(256,dtype=np.uint16)[:,None]*257,3,axis=1)
    rgb = np.full((256,3),200.)
    out = adjust(rgb,codes,1.)
    protected = (codes[:,0]<=165*257)|(codes[:,0]>=250*257)
    np.testing.assert_array_equal(rgb[protected],out[protected])
    assert np.all(out[220]>rgb[220])
    assert inspect(rgb,codes,0.,adjust)["passed"]
    assert not inspect(rgb,codes,1.,adjust)["passed"]
    np.testing.assert_array_equal(adjust(rgb,codes,None),rgb)
