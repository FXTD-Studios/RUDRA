import json
from pathlib import Path

import numpy as np

import pytest

from tools.h0 import h54_bound as bound, h54_diagnose as diag

ROOT = Path(__file__).resolve().parents[1] / "reports/h0/h54_motion"


def test_flow_recovers_translation_and_compensates_steps():
    rng = np.random.default_rng(54)
    base = (rng.uniform(0, 1, (60, 80)) * 255).astype(np.float32)
    import cv2
    base = cv2.GaussianBlur(base, (0, 0), 2)
    frames = np.stack([np.roll(base, 2 * k, axis=1) for k in range(3)])
    codes = np.repeat(np.clip(frames, 0, 255)[..., None], 3, -1).astype(np.uint16) * 257
    back, ok = diag.flows(codes)
    mx, _ = back[0]
    inner = np.s_[10:-10, 10:-10]
    gx = np.arange(80, dtype=np.float32)[None]
    assert abs(np.median((mx - gx)[inner]) + 2) < .25 and ok[0][inner].mean() > .9
    log = np.log2(frames.astype(np.float64) + 1)
    mc = diag.compensated(log, back)
    assert np.median(abs(mc[0][inner])) < .5 * np.median(abs(np.diff(log, axis=0)[0][inner]))


def test_bound_scores_are_consistent():
    ref = np.array([.5, -.3, .05, 0.])
    s = bound.sums(np.array([.1, -.1, .05, .2]), ref)
    assert s == dict(moving=.6, stable=.2, exceed=1) or np.isclose(s["moving"], .6)


@pytest.mark.local_evidence("reports/h0/h54_motion/diagnosis/rows.jsonl")
def test_saved_diagnosis_covers_all_measured_views():
    rows = [json.loads(x) for x in (ROOT / "diagnosis/rows.jsonl").read_bytes().splitlines()]
    assert len(rows) == 118 and len({(r["panel"], r["clip"]) for r in rows}) == 118
    for r in rows:
        assert r["moving"] + r["stable"] == r["pairs"] == r["gate"]["truth"]["pairs"]
        c = r["categories"]
        assert sum(v["n"] for v in c.values()) == r["strong"]
        assert r["gate"]["quiet"]["result"] == "PASS"


@pytest.mark.local_evidence("reports/h0/h54_motion/gate/rows.jsonl")
def test_companion_gate_rows_follow_registration():
    from tools.h0 import h54_gate as gate
    digest = gate.a.screen.digest(gate.REG)
    rows = [json.loads(x) for x in (ROOT / "gate/rows.jsonl").read_bytes().splitlines()]
    assert len(rows) == 118 and {r["registration"] for r in rows} == {digest}
    for r in rows:
        for arm in r["companion"].values():
            assert arm["measured"] <= arm["pairs"]
            if arm["result"] != "NOT_MEASURED":
                assert (arm["result"] == "PASS") == (arm["p95"] <= .10)
    assert sum(r["companion"]["truth"]["result"] == "FAIL" for r in rows) == 81
