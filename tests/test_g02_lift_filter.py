import numpy as np
import pytest

from tools.t3.lift_filter import colour, decision, filter_only, lift_only, summarize


def test_stability_requires_strict_improvement_and_complete_controls():
    def arm():
        return dict(brightness=dict(verdict="FAIL"), stability=dict(verdict="PASS"),
                    candidate=dict(bands=dict(shadows=dict(p95=.05))))
    rows = [dict(clip=str(i), control=i < 2, shipped=arm()["candidate"],
                 lift=arm(), filter=arm(), both=arm()) for i in range(4)]
    assert not summarize(rows)["filter_stability_passed"]
    rows[2]["filter"]["candidate"]["bands"]["shadows"]["p95"] = .04
    assert summarize(rows)["filter_stability_passed"]
    rows[3]["filter"]["stability"]["verdict"] = "INCOMPLETE"
    assert not summarize(rows)["filter_stability_passed"]
    with pytest.raises(ValueError):
        summarize(rows[:3])
from tools.t3.shadow_fir import LUT, ShadowHistory


def test_colour_preserves_ratios_and_reports_lost_pixels():
    a = np.array([[1., 2., 3.], [2., 1., 1.], [1., 1., 2.]])
    result = colour(a, a*np.array([[2.], [0.], [1.]]), np.array([True, True, False]))
    assert result == dict(positive=1, lost=1, colour_p95=0.)
    assert colour(a, a, np.zeros(3,bool))["colour_p95"] is None


def test_stability_is_separate_from_brightness_and_keeps_failures():
    def arm(value):
        return dict(mae=2., bands=dict(shadows=dict(p95=value)), colour_p95=0., lost=0)
    r = dict(shipped=arm(.08), candidate=arm(.06), changed=1000, failed=["level"], missing=[])
    assert decision(r)["verdict"] == "FAIL"
    assert decision(r, True)["verdict"] == "PASS"
    r["changed"] = 999
    assert decision(r, True)["verdict"] == "INCOMPLETE"
    r["candidate"]["mae"] += .02
    assert "level regression" in decision(r, True)["failed"]
    r["candidate"]["colour_p95"] = .006
    r["candidate"]["bands"]["shadows"]["p95"] = .09
    assert decision(r, True)["failed"] == ["level regression", "p95 regression", "colour"]


@pytest.mark.parametrize("transform", [lift_only, filter_only])
def test_single_arms_and_boundary(transform):
    codes = np.repeat(np.array([[0,20,40,64,255]],np.uint16)[...,None]*257,3,axis=2)
    x = LUT[np.full(codes.shape,12000)]
    y = LUT[np.full(codes.shape,12100)]
    h = ShadowHistory()
    a = transform(x,codes,h,True)
    b = transform(y,codes,h,False)
    for value,raw in ((a,x),(b,y)):
        np.testing.assert_array_equal(value[:,[0,2,3,4]],raw[:,[0,2,3,4]])
    if transform is filter_only:
        np.testing.assert_array_equal(a,x)
        assert np.all(b[:,1] < y[:,1])
        np.testing.assert_array_equal(transform(y,codes,h,True),y)
    else:
        assert np.all(a[:,1] > x[:,1])
        np.testing.assert_array_equal(b, transform(y,codes,ShadowHistory(),True))
