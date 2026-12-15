import numpy as np
import pytest

from tools.g13.isolate import errors, options, qualifies


def test_encoder_arms_leave_production_args_untouched():
    args = ["-crf", "12", "-x265-params", "repeat-headers=1"]
    assert options(args, "crf6")[1] == "6"
    assert options(args, "lossless") == ["-x265-params", "repeat-headers=1:lossless=1"]
    qp = options(args, "qp4")
    assert "-crf" not in qp and "qp=4:psy-rd=0:psy-rdoq=0" in qp[-1]
    assert options(args, "shipped") == args and args[1] == "12"
    with pytest.raises(ValueError):
        options(args, "bad")


def test_measure_distinct_chroma_planes():
    values = np.array([2, 2, 2, 2, 3, 5], dtype="<u2")
    assert errors(bytes(12), values.tobytes(), (1, 2, 2)) == [2., 3., 5.]


def test_gate_rejects_any_regression():
    row = dict(result="PASS", neighbourhood={"result": "PASS"}, suppressed=3,
               residual_p95=.12, rmse=[2., 3., 5.])
    assert qualifies(row, row)
    for change in [dict(result="NOT_MEASURED"), dict(result="FAIL"), dict(neighbourhood={"result": "FAIL"}),
                   dict(suppressed=4), dict(residual_p95=.121), dict(rmse=[1., 3., 5.1])]:
        assert not qualifies(row | change, row)
