"""Decision checks for the registered offline G03 speed comparison."""
import json

import pytest

from tools.g13.video_cost import ARMS, KEYS, options, select
from tools.g13.video_cost_check import CHECK, assess


def rows():
    return {(key, arm): {"bytes": 100 if arm == "qp1" else 90, "qualifies": True}
            for key in KEYS for arm in ("qp1", *ARMS)}


def test_selection_preserves_all_quality_and_cost_requirements():
    data = rows()
    assert select(data) == ARMS[0]
    data[KEYS[-1], ARMS[0]]["qualifies"] = False
    data[KEYS[0], ARMS[1]]["bytes"] = 91
    data[KEYS[0], ARMS[2]]["bytes"] = 101
    data[KEYS[1], ARMS[2]]["bytes"] = 60
    assert select(data) is None
    data[KEYS[0], ARMS[2]]["bytes"] = 100
    assert select(data) == ARMS[2]


def test_selection_cannot_ignore_missing_case():
    data = rows()
    del data[KEYS[-1], ARMS[-1]]
    with pytest.raises(KeyError):
        select(data)


def test_additional_scenes_keep_unknown_and_failure_distinct():
    scenes = json.loads(CHECK.read_bytes())["data"]
    data = {(name+"_"+fmt, arm): dict(bytes=100 if arm == "qp1" else 90, result="PASS", qualifies=True)
            for name in scenes for fmt in ("hdr10", "hlg")
            for arm in ("shipped", "lossless", "qp1", "medium3")}
    data[scenes[0]+"_hlg", "medium3"].update(result="NOT_MEASURED", qualifies=False)
    decision = assess(data, "medium3")
    assert decision["passed"] and decision["support"] == {"hdr10": 3, "hlg": 2}
    data[scenes[1]+"_hlg", "medium3"].update(result="NOT_MEASURED", qualifies=False)
    assert not assess(data, "medium3")["passed"]
    data[scenes[1]+"_hlg", "medium3"].update(result="FAIL")
    decision = assess(data, "medium3")
    assert not decision["passed"] and decision["failures"] == [scenes[1]+"_hlg"]


@pytest.mark.parametrize("arm,preset,qp", [("medium3", "medium", 3), ("medium2", "medium", 2),
                                            ("fast2", "fast", 2), ("qp1", "slow", 1)])
def test_options(arm, preset, qp):
    assert options(arm, "hdr-opt=1") == [
        "-preset", preset, "-x265-params", f"hdr-opt=1:qp={qp}:psy-rd=0:psy-rdoq=0"]
    assert options("shipped", "original") == ["-preset", "medium", "-crf", "12", "-x265-params", "original"]
    with pytest.raises(ValueError):
        options("fast9", "test")
