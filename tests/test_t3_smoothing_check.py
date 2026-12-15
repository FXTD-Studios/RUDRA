"""tools/t3/smoothing_check.py: the synthetic exposure clips, the lag and trail measures, and the registered pass rule."""
import json
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(REPO / "tools" / "t3")]
import smoothing_check as sc  # noqa: E402


def test_registration_names_the_same_candidates():
    reg = json.loads(sc.REG.read_text(encoding="utf-8"))
    assert reg["candidates"] == {k: v for k, v in sc.VARIANTS.items() if k != "shipped"}


def test_exposure_gains_step_and_ramp():
    s = sc.exposure_gains("step", 0.5)
    assert s[sc.CHANGE - 1] == 0 and s[sc.CHANGE] == 0.5 and s[-1] == 0.5
    r = sc.exposure_gains("ramp", 2.0)
    assert r[sc.CHANGE - 1] == 0 and 0 < r[sc.CHANGE] < 2.0 and r[sc.RAMP_END - 1] == 2.0 and r[-1] == 2.0
    assert np.all(np.diff(r) >= 0)


def test_apply_exposure_is_a_linear_light_gain():
    c = np.full((2, 2, 3), 100, np.uint8)
    up = sc.apply_exposure(c, 1.0)
    expect = round(min(((100 / 255) ** 2.4 * 2) ** (1 / 2.4), 1) * 255)
    assert int(up[0, 0, 0]) == expect
    assert sc.apply_exposure(c, 0.0).tolist() == c.tolist()
    assert int(sc.apply_exposure(np.full((1, 1, 3), 250, np.uint8), 2.0)[0, 0, 0]) == 255


def test_settle_lag_counts_frames_until_steady():
    x = np.r_[np.zeros(16), np.linspace(0.2, 1.0, 5), np.ones(27)]
    assert sc.settle_lag(x, 16) == 4          # frames 16..19 are more than 0.05 off the settled 1.0
    assert sc.settle_lag(np.r_[np.zeros(16), np.ones(32)], 16) == 0


def test_trail_cancels_a_constant_exposure_offset():
    rng = np.random.default_rng(0)
    sdr = [rng.integers(20, 200, (16, 16, 3)).astype(np.uint8) for _ in range(3)]
    truth = [rng.uniform(0.05, 2.0, (16, 16, 3)) for _ in range(3)]
    out = [t * 3.7 for t in truth]            # same changes, other exposure; RGB weights differ, so close, not 0
    assert sc.trail_p95(out, truth, sdr) < 0.5
    same = sc.trail_p95([t.copy() for t in truth], truth, sdr)
    assert same is not None


def summary(sh_med, sh_p90, pu, trail, lag, fails=0):
    fl = {b: {"median": 0.01, "p90": 0.02, "fail": 0, "measured": 10} for b in sc.BANDS}
    fl["shadows"] = {"median": sh_med, "p90": sh_p90, "fail": fails, "measured": 10}
    return {"flicker": fl, "pu_-3ev": pu, "pu_+3ev": pu, "trail_median": trail, "lag": {"a": lag}}


def test_verdict_applies_every_registered_check():
    s = {"variants": {"shipped": summary(0.025, 0.078, 50.0, 0.10, 1),
                      "ts05": summary(0.015, 0.050, 49.95, 0.11, 3),
                      "ts1": summary(0.010, 0.038, 49.80, 0.10, 4)}}
    v = sc.verdict(s)
    assert v["ts05"]["pass"] is True
    assert v["ts1"]["pass"] is False
    assert not v["ts1"]["checks"]["pu_m3_within_0.1"] and not v["ts1"]["checks"]["lag_within_2_frames"]


def test_amended_defaults_are_96_frames_and_a_hundredth_of_a_stop():
    reg = json.loads(sc.REG.read_text(encoding="utf-8"))
    assert "96 frames" in reg["amendment_1"]["change"] and "0.01 stop" in reg["amendment_1"]["change"]
    assert sc.N_SYNTH == 96 and sc.SETTLE_TOL == 0.01


def test_a_tight_tolerance_sees_a_tail_the_loose_one_missed():
    tail = np.r_[np.zeros(16), 1.0 - 0.03 * 0.8 ** np.arange(80)]
    assert sc.settle_lag(tail, 16, 0.05) == 0
    assert sc.settle_lag(tail, 16, 0.01) > 0


def synth_row(clip, v, n, series, key="step_up"):
    return {"kind": "synth", "clip": clip, "key": key, "variant": v, "n": n, "lag": 0, "series": list(series)}


def test_lag_gaps_compare_each_setting_with_shipped_and_keep_runs_apart():
    base = np.r_[np.zeros(16), np.ones(80)]
    rows = [synth_row("a", "shipped", 96, base), synth_row("a", "ts1", 96, base - 0.02),
            synth_row("a", "ts05", 96, base), synth_row("a", "ts1", 48, base[:48] - 0.5)]
    g = sc.lag_gaps(rows, 96)
    assert abs(g["ts1"]["step_up"]["+4"] - 0.02) < 1e-9 and g["ts05"]["step_up"]["+8"] == 0.0
    s = sc.summarise(rows, 96)
    assert s["synth_frames"] == 96 and list(s["variants"]["ts1"]["lag"]) == ["a"]
