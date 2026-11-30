"""1.5 Step 10: the gate's paired, shot-clustered bootstrap (tools/step10_baselines.py gate)."""
import sys
from pathlib import Path

import pytest

pytest.importorskip("cv2")
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import step10_baselines as sb  # noqa: E402


def _entry(aid, kind, shot, s10, ref, learned=None, knee=0.0):
    m = {"step10": dict(s10), "analytic_shoulder": dict(ref)}
    if learned:
        m["learned_aces2"] = dict(learned)
    return {"asset_id": aid, "kind": kind, "shot": shot, "methods": m, "below_knee_max_stops": knee}


def test_a_clear_gain_on_every_measure_passes_and_a_mixed_one_does_not():
    good = {f"m{i}": _entry(f"m{i}", "meridian", f"s{i // 2}",
                            {"pu_-3ev": 35.5 + 0.01 * i, "pu_+3ev": 25.2, "cvvdp": 7.95},
                            {"pu_-3ev": 34.9, "pu_+3ev": 24.6, "cvvdp": 7.85}) for i in range(40)}
    g = sb.gate(good)
    assert g["part1_pass"] and g["part4_pass"]
    v = g["part1"]["meridian/pu_-3ev"]
    assert v["shots"] == 20 and v["frames"] == 40 and v["ci95"][0] > 0 and v["gain"] == pytest.approx(0.795, abs=1e-3)
    # The same, but CVVDP worse on half the shots: its interval reaches below zero, so part (1) fails.
    mixed = {k: _entry(k, "meridian", e["shot"], {**e["methods"]["step10"], "cvvdp": 7.95 if int(k[1:]) % 4 < 2 else 7.70},
                       e["methods"]["analytic_shoulder"]) for k, e in good.items()}
    g = sb.gate(mixed)
    assert not g["part1"]["meridian/cvvdp"]["pass"] and not g["part1_pass"]


def test_cvvdp_not_measured_fails_the_gate_and_the_knee_limit_is_0_01_stop():
    e = {f"m{i}": _entry(f"m{i}", "moves", f"c{i}", {"pu_-3ev": 33, "pu_+3ev": 28}, {"pu_-3ev": 31, "pu_+3ev": 27},
                         knee=0.02 if i == 3 else 0.0) for i in range(10)}
    g = sb.gate(e)
    assert g["part1"]["moves/cvvdp"] == {"measured": False}
    assert not g["part1_pass"]
    assert g["part4_below_knee_max_stops"] == 0.02 and not g["part4_pass"]


def test_the_learned_route_is_compared_from_the_baselines_cache_and_never_gated():
    run = {f"m{i}": _entry(f"m{i}", "meridian", f"s{i}", {"pu_-3ev": 35, "pu_+3ev": 25, "cvvdp": 7.9},
                           {"pu_-3ev": 34, "pu_+3ev": 24, "cvvdp": 7.8}) for i in range(12)}
    base = {k: {"asset_id": k, "kind": "meridian", "methods": {"learned_aces2": {"pu_-3ev": 36, "pu_+3ev": 25.5, "cvvdp": 7.7}}}
            for k in run}
    g = sb.gate(run, base)
    assert g["part1_pass"]
    assert g["vs_learned_aces2_reported"]["meridian/pu_-3ev"]["gain"] == pytest.approx(-1.0)
    assert g["vs_learned_aces2_reported"]["meridian/cvvdp"]["gain"] == pytest.approx(0.2)
