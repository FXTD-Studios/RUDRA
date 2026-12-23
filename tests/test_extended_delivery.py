"""Regression checks for the development QA timing experiment."""
import pytest

from tools.g13.extended_summary import timing


def samples():
    return [dict(qa=c=="B",target="hdr10",quality="qp4",decoded="same",maxcll=960,maxfall=72,
                 seconds=t,peak=10+i) for i,(c,t) in enumerate(zip("ABBAAB",[10,11,11,20,9,15]))]


def test_timing_limit_and_medians():
    result = timing(samples())
    assert (result["off"],result["on"],result["off_peak"],result["on_peak"]) == (10,11,14,15)
    assert result["within_budget"]
    rows = samples()
    rows[1]["seconds"] = 11.01
    assert not timing(rows)["within_budget"]


@pytest.mark.parametrize("key,value", [("qa",True),("quality","shipped"),("target","hlg"),
                                       ("decoded","other"),("maxcll",955),("maxfall",70)])
def test_reject_wrong_pair(key,value):
    rows = samples()
    rows[0][key] = value
    with pytest.raises(ValueError):
        timing(rows)


def test_reject_missing_run():
    with pytest.raises(ValueError):
        timing(samples()[:-1])
