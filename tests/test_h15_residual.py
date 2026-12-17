import numpy as np
import pytest

from tools.h0.h15_residual import check, measure, split, verify


def rgb(values):
    return np.repeat(np.asarray(values, dtype=float)[:, None], 3, axis=1)


def test_priority_and_additive_limits():
    p = rgb([100,100,100,0,20,400,100])
    p[5] = [800,200,200]
    src = rgb([165,200,200,200,200,200,200])
    codes = rgb([250,165,250,200,200,200,200])*257
    target = rgb([400,400,400,400,400,900,350])
    x = split(p,codes,src,target)
    assert check(x)<1e-9
    np.testing.assert_array_equal(x[:4,:4],np.diag(x[:4,-2]))
    np.testing.assert_array_equal(x[:4,4:7],0)
    assert x[4,4]==pytest.approx(np.log2(80/400))
    assert x[5,5]<-.5
    assert abs(x[6,-1])<.001
    x[0,0] += .01
    with pytest.raises(ValueError):
        check(x)


def test_signed_boundary_crossings_and_missing_motion():
    frames = np.full((3,4,5,3),220,np.uint8)
    codes = frames.astype(np.uint16)*257
    codes[1] = 250*257
    p = np.full(frames.shape,300.)
    truth = p.copy()
    truth[1] = 600
    r = measure(p,codes,frames,truth)
    assert r["terms"]["decoded_high"]["count"]==r["pairs"]==40
    assert r["hard"]==pytest.approx(1,abs=.001)
    assert r["terms"]["decoded_high"]["without"]<.001
    empty = measure(p,codes,frames,p)
    assert empty["pairs"]==0 and empty["hard"] is None


def test_reject_denominator_drift():
    row = dict(clip="a",look="aces1",scene="s",n=50)
    old = dict(row,shipped=dict(motion_pairs=1000,motion=.4))
    with pytest.raises(ValueError):
        verify(dict(row,pairs=999,shipped=.4),old)


def test_historical_replay_records_drift_and_rejects_verdict_change():
    from tools.h0.h15_residual import historical
    meta = dict(clip="a",look="aces1",scene="s",n=50)
    old = dict(meta,shipped=dict(motion_pairs=1000,motion=.4),
               hard=dict(motion_pairs=1000,motion=.5))
    row = dict(meta,pairs=1000,shipped=.4,hard=.50001)
    historical(row,old)
    assert row["hard_drift"]==pytest.approx(.00001)
    with pytest.raises(ValueError,match="verdict"):
        historical(dict(row,hard=.41),old)
    with pytest.raises(ValueError):
        historical(dict(row,pairs=999),old)
