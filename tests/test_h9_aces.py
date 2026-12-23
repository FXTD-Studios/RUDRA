import numpy as np
import pytest

from tools.h0 import h9_aces as h9
from tools.h0.h9_report import check, report, temporal
from tools.h0.h9_gate import partition, summary


def test_protected_entries_are_distinct_from_highlight_support():
    src = np.repeat(np.array([165,165,200,200,200],np.uint8)[:,None],3,axis=1)
    code = np.repeat(np.array([166,165,240,249,250],np.uint16)[:,None]*257,3,axis=1)
    part = partition(src,code,np.array([False,True,True,True,True]))
    assert part == dict(low=1,inside=2,high=1,risk=1,max_shift=1.)
    assert not summary([dict(part,n=4)])["passed"]
    assert summary([dict(part,n=4,risk=0)])["passed"]


def test_primary_requires_bright_and_unclipped():
    ref = np.repeat(np.array([202.,204.,999.,1001.,300.])[:,None],3,axis=1)
    src = np.zeros((5,3), np.uint8)
    src[-1,0] = 250
    np.testing.assert_array_equal(h9.primary(src,ref),[False,True,True,False,False])


def test_ramp_envelope_and_lowest_exposure_tie(monkeypatch):
    def ramp(x,recipe):
        v = np.clip(x/4,0,1)
        v[200] = v[190]
        return v
    monkeypatch.setattr(h9.sdr_paths,"render_codes",ramp)
    table = h9.inverse({})
    assert table.shape == (3,65536)
    assert np.all(np.diff(table) >= 0)
    assert table[0,-1] == pytest.approx(4,abs=.01)
    np.testing.assert_allclose(table[:,32768],2.,atol=.001)


def test_encoded_cutoffs_and_peak_guard():
    codes = np.repeat(np.array([[0,165,220,249,250,255,220]],np.uint16)[...,None]*257,3,axis=2)
    rgb = np.full(codes.shape,400.)
    rgb[0,-1] = 1200.
    table = np.full((3,65536),50.)
    out = h9.adjust(rgb,codes,table)
    indices = [0,1,4,5,6]
    np.testing.assert_array_equal(out[:,indices],rgb[:,indices])
    assert np.all(out[:,2:4] == h9.LIMIT)
    table[:] = 0
    out = h9.adjust(rgb,codes,table)
    assert np.allclose(out[:,2:4],100,atol=.1)


def arm(error=1):
    p = dict(primary=dict(mae_median=error),contrast_error_p95_stops=.1,
             median_itp_hue_degrees=1.,median_colour_only_de_itp=2.,
             raw_pu={key:dict(db=30.) for key in ("-3","0","3")})
    return dict(picture=p,bands={"highlights":dict(pairs=1000,result="PASS",p95=.05)},
                motion_pairs=1000,motion=.2,changed=100,active=70,original_low=0)


def test_temporal_support_and_known_failure():
    x,y = arm(),arm()
    assert temporal(x,y) == dict(failed=[],missing=[])
    y["motion_pairs"] = 999
    y["bands"]["highlights"].update(p95=.12,result="FAIL")
    result = temporal(x,y)
    assert "motion" in result["missing"]
    assert "flicker highlights" in result["failed"]


def test_scene_weights_and_missing_endpoints():
    rows = [dict(scene=i,clip=str(i),n=100,shipped=arm(),version=arm(.5)) for i in range(8)]
    assert check(rows,"version")["passed"]
    rows.append(dict(scene=0,clip="other",n=100,shipped=arm(),version=arm(.9)))
    assert check(rows,"version")["candidate"]["error"] == pytest.approx(.525)
    rows[-1]["version"]["picture"]["median_itp_hue_degrees"] = None
    rows[-1]["version"]["original_low"] = 1
    result = check(rows,"version")
    assert "protected" in result["failed"] and "hue" in result["missing"]
    assert "scenes" in check(rows[:7],"version")["missing"]
    with pytest.raises(ValueError):
        report(rows)
