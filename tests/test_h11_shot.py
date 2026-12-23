import numpy as np
import pytest

from tools.h0.h11_shot import blind_ev, shot_gain, apply, prev, h
from tools.h0.h11_report import exposure, subsets, summarize, matched_motion


def neutral_codes(n,code):
    return np.full((n,32,32,3),code*257,np.uint16)


def test_shot_support_and_robust_gain():
    codes = neutral_codes(9,220)
    light = np.full(codes.shape,203.)
    light[:4] *= 4
    gain = shot_gain(light,codes,lambda q:np.full(len(q),2.),0.)
    assert gain["gain"] == pytest.approx(1.)
    assert gain["counts"] == [64]*9
    assert shot_gain(light,codes,lambda q:np.ones(len(q)),None)["gain"] is None
    codes[:5] = 0
    assert shot_gain(light,codes,lambda q:np.ones(len(q)),0.)["gain"] is None


def test_single_gain_and_protected_endpoints():
    codes = neutral_codes(1,220)[0]
    codes[0] = 165*257
    codes[1] = 250*257
    rgb = np.full(codes.shape,300.)
    rgb[2] = 1200.
    rgb[3] = 0
    w = prev.weight(codes)
    lifted = apply(rgb,w,2)
    np.testing.assert_array_equal(lifted[:4],rgb[:4])
    assert np.all(lifted[4:] == h.LIMIT)
    np.testing.assert_array_equal(apply(rgb,w,None),rgb)
    np.testing.assert_array_equal(apply(rgb,w,0),rgb)
    assert np.allclose(apply(rgb,w,-1)[4:],150.,atol=.02)


def test_blind_grey_assumption_and_minimum():
    codes = neutral_codes(5,100)
    tables = [np.full((3,65536),x) for x in (.18,.72)]
    ev,n = blind_ev(codes,tables)
    assert ev == pytest.approx(1.)
    assert n == 5
    codes[0] = 250*257
    assert blind_ev(codes,tables)==(None,4)


def test_exposure_uses_scene_weights_and_keeps_missing():
    def row(i,scene,ev):
        return dict(clip=i,scene=scene,recorded_ev=1.,estimated_ev=ev)
    rows = [row(0,"a",1.),row(1,"a",.5),row(2,"b",1.)]
    result = exposure(rows)
    assert result["blind"]==pytest.approx(.125)
    assert result["passed"]
    rows.append(row(3,"c",None))
    assert not exposure(rows)["passed"]
    assert not exposure([row(0,"a",0.)])["passed"]


def test_pair_support_rejects_mismatch():
    parts = {a:{k:dict(n=2,tail=1,p95=None) for k in ("all","away","plateau")}
             for a in ("known","blind","continuous","shipped")}
    rows = [dict(parts=parts)]
    assert subsets(rows)["away"]["known"]["median_clip_p95"] is None
    parts["known"]["away"]["n"] = 3
    with pytest.raises(ValueError):
        subsets(rows)
    with pytest.raises(ValueError):
        summarize([], {})


def test_equal_scene_times_exposure_cannot_be_identified(monkeypatch):
    from tools.h0.h11_control import control

    def forward(src,recipe):
        light = src*np.float32(2.**recipe["render_ev"])
        # Keep the +/-1 stop wedge above the code-16 exclusion boundary.
        return 3*light/(1+3*light)

    monkeypatch.setattr(h.sdr_paths,"render_codes",forward)
    u = np.arange(65536,dtype=float)/65535.
    lut = np.tile(u/(3*np.maximum(1-u,1e-6)),(3,1))
    r = control("synthetic",[lut,lut])
    assert r["distinct_codes"]==5
    assert r["tracks"] and not r["invariant"]
    assert r["steps"]==r["drift"]


def test_descriptive_motion_comparison_excludes_fallback_and_missing():
    good = dict(failed=[],missing=[])
    fail = dict(failed=["motion"],missing=[])
    missing = dict(failed=[],missing=["motion"])
    ref = dict(checks=dict(a=fail,b=good,c=missing,d=fail))
    new = dict(checks=dict(a=good,b=fail,c=good,d=missing),fallback=["a"])
    assert matched_motion(ref,new)==dict(clips=1,h10=0,h11=1)
