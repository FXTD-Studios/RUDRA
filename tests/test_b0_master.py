"""The B0 master read's registered gate (configs/b0_master_flicker_1_5.json, tools/b0/master.py): no rendering here."""
import json
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(REPO / "tools" / "b0")]
import master  # noqa: E402


def qa(**verdicts):
    return {"checks": [{"id": f"temporal.still_p95.{b}", "verdict": v} for b, v in verdicts.items()]}


def test_registration_keeps_the_limit_and_the_meter():
    reg = json.loads(master.REG.read_text(encoding="utf-8"))
    assert reg["pass_fail"]["limit_stops"] == 0.10
    assert master.V2_QA_CONFIG_SHA in reg["measure"]["meter"]
    assert "ffv1rgb16" in reg["change"]


def test_a_band_not_measured_is_never_a_pass():
    assert master.clip_flicker_verdict(master.band_verdicts({"checks": []})) == "NOT_MEASURED"
    v = master.band_verdicts(qa(shadows="PASS"))
    assert v["clipped"] == "NOT_MEASURED" and master.clip_flicker_verdict(v) == "PASS"


def test_one_failing_band_fails_the_clip_and_the_gate():
    rows = [{"clip": "a", "qa": qa(shadows="PASS", midtones="PASS", highlights="PASS", clipped="PASS")},
            {"clip": "b", "qa": qa(shadows="PASS", midtones="REVIEW", highlights="PASS", clipped="FAIL")}]
    g = master.gate(rows)
    assert g["gate"] == "FAIL" and g["fail_clips"] == ["b"] and g["band_fail"]["clipped"] == 1
    assert g["clips"] == {"PASS": 1, "REVIEW": 0, "FAIL": 1, "NOT_MEASURED": 0}


def test_review_alone_does_not_fail_the_gate_but_is_listed():
    rows = [{"clip": "a", "qa": qa(shadows="REVIEW")}]
    g = master.gate(rows)
    assert g["gate"] == "PASS" and g["review_clips"] == ["a"]


def test_no_clips_is_not_a_pass():
    assert master.gate([])["gate"] == "FAIL"
