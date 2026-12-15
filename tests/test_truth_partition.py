import numpy as np
import pytest

from tools.t3.truth_partition import Partition


@pytest.mark.parametrize("truth_change,group", [(0, "static"), (.2, "changing"), (.05, "unknown")])
def test_truth_partition(truth_change, group):
    meter = Partition(cuts=[])
    rgb = np.ones((64, 64, 3), dtype=np.float32)
    codes = np.full(rgb.shape, 255, np.uint8)
    for i in (0, 1):
        meter.observe(rgb*300*2**(.2*i), codes, rgb*2**(truth_change*i), .005/203, i)
    r = meter.result()
    assert r["legacy"]["result"] == "FAIL"
    assert r[group]["pairs"] >= 62*62
    assert r["static"]["result"] == ("FAIL" if group == "static" else "NOT_MEASURED")
    if group == "changing":
        assert r["changing_residual_p95"] <= .002


def test_auto_cut_can_hide_a_global_pulse():
    meter = Partition()
    rgb = np.full((64, 64, 3), 300., dtype=np.float32)
    for i in (0, 1):
        meter.observe(rgb*2**(.2*i), np.full(rgb.shape, 255, np.uint8), rgb, .005, i)
    assert meter.result()["legacy"]["result"] == "NOT_MEASURED"
