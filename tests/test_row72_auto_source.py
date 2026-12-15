"""Checklist row 72 (gap 1): the frozen Auto Source rule and its gate's arithmetic (tools/row72_auto_source.py). No data."""
import importlib.util
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("row72", REPO / "tools" / "row72_auto_source.py")
g = importlib.util.module_from_spec(spec)
sys.modules["row72"] = g
spec.loader.exec_module(g)


def f(top230=-1.5, pile255=-4.0, flat255=0.0):
    return {"top230": top230, "pile255": pile255, "flat255": flat255}


def test_soft_roll_off_to_near_white_is_reinhard():
    d = g.decide(f())
    assert d["source"] == "reinhard" and "softly" in d["reason"]


def test_each_condition_alone_keeps_the_shoulder():
    assert g.decide(f(top230=-2.5))["source"] == "bt1886_shoulder"          # the limit itself is not above it
    assert g.decide(f(top230=-3.0))["reason"] == "the shot does not reach near white"
    assert g.decide(f(pile255=-2.0))["source"] == "bt1886_shoulder"
    assert "pile up" in g.decide(f(pile255=1.0))["reason"]
    assert g.decide(f(flat255=0.02))["source"] == "bt1886_shoulder"
    assert "flat" in g.decide(f(flat255=0.5))["reason"]


def test_the_rule_is_the_registered_one():
    import json
    exp = json.loads((REPO / "configs" / "experiments" / "row72_auto_source_softroll_1_5.json").read_text())
    assert exp["rule"]["thresholds"] == g.RULE
    assert exp["rule"]["frames_per_shot"] == g.FRAMES_PER_SHOT


def test_frames_are_spread_evenly_with_both_ends():
    assert g.spread(5) == [0, 1, 2, 3, 4]
    s = g.spread(100)
    assert len(s) == 12 and s[0] == 0 and s[-1] == 99
    assert g.spread(12) == list(range(12))


def test_the_bootstrap_resamples_shots_with_the_registered_seed():
    d = {"a": [1.0, 2.0], "b": [-1.0], "c": [0.0, 0.5, 1.0]}
    assert g.cluster_bootstrap(d) == g.cluster_bootstrap(d)
    m, lo, hi = g.cluster_bootstrap(d)
    assert abs(m - np.mean([1.0, 2.0, -1.0, 0.0, 0.5, 1.0])) < 1e-12 and lo <= m <= hi


def test_a_shot_left_on_the_shoulder_counts_zero_gain(tmp_path, monkeypatch):
    import json
    monkeypatch.setattr(g, "OUT", tmp_path)
    monkeypatch.setattr(g, "STEP20", tmp_path)
    monkeypatch.setitem(g.ROWS, "aom", ["rows.jsonl"])
    feats = [{"asset_id": "x1", "shot": "T:1", "features": f()}, {"asset_id": "y1", "shot": "T:2", "features": f(top230=-4)}]
    (tmp_path / "features_aom.jsonl").write_text("\n".join(json.dumps(r) for r in feats))
    rows = []
    for a, shot, gain in (("x1", "T:1", 2.0), ("x2", "T:1", 4.0), ("y1", "T:2", -5.0)):
        rows.append({"asset_id": a, "shot": shot, "methods": {"bt1886_shoulder": {"pu_-3ev": 30.0, "pu_+3ev": 30.0},
                                                              "reinhard": {"pu_-3ev": 30.0 + gain, "pu_+3ev": 30.0 + gain}}})
    (tmp_path / "rows.jsonl").write_text("\n".join(json.dumps(r) for r in rows))
    r = g.real_result("aom")
    assert r["reinhard_shots"] == 1 and r["shots"] == 2
    assert abs(r["pu_-3ev"]["rule"][0] - (2.0 + 4.0 + 0.0) / 3) < 1e-12       # T:2 stays on the shoulder: 0
    assert abs(r["pu_-3ev"]["reinhard_always"][0] - (2.0 + 4.0 - 5.0) / 3) < 1e-12


def test_nothing_runs_before_approval(tmp_path, monkeypatch):
    monkeypatch.setattr(g, "EXP", tmp_path / "missing.json")
    assert g.main(["real", "--set", "aom"]) == 1


def test_flicker_rises_are_compared_at_the_meters_resolution():
    # step10_flicker.Meter reports bin edges 0.001 stop apart: a rise of ten bins is exactly the limit, not over it
    assert 0.131 - 0.121 > 0.01                       # what a float subtraction reads
    assert g.rise({"t_reinhard": 0.131, "t_shoulder": 0.121}) == 0.01
    assert g.rise({"t_reinhard": 0.132, "t_shoulder": 0.121}) > 0.01
