"""Checklist row 33: the fast v5 mode gate's rules (tools/row33_fast_v5_gate.py), on made-up numbers. No GPU."""
import importlib.util
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("row33_gate", REPO / "tools" / "row33_fast_v5_gate.py")
g = importlib.util.module_from_spec(spec)
sys.modules["row33_gate"] = g
spec.loader.exec_module(g)


def test_a_meter_within_the_limit_must_stay_within_it():
    assert g.meter_ok(0.0299, 0.0263, 0.03, 0.005) is True
    assert g.meter_ok(0.0301, 0.0263, 0.03, 0.005) is False
    assert g.meter_ok(0.031, None, 0.03, 0.005) is False      # v5 measured nothing: the limit holds


def test_where_v5_is_over_the_limit_the_fast_mode_may_be_a_little_above_it():
    assert g.meter_ok(0.083, 0.0781, 0.03, 0.005) is True       # 01V's stripes at 20 steps: 0.0781
    assert g.meter_ok(0.084, 0.0781, 0.03, 0.005) is False
    assert g.meter_ok(0.127, 0.117, 0.10, 0.01) is True         # water's flicker at 20 steps: 0.117
    assert g.meter_ok(0.128, 0.117, 0.10, 0.01) is False


def test_a_meter_with_nothing_to_measure():
    assert g.meter_ok(None, None, 0.03, 0.005) is None
    assert g.meter_ok(None, 0.02, 0.03, 0.005) is True


def test_speed_needs_fifteen_percent_off():
    assert g.speed_ok(85.0, 100.0)
    assert not g.speed_ok(85.1, 100.0)


def test_outside_the_mask_is_bit_for_bit():
    m = {c: np.full((4, 5), 0.5, np.float16) for c in "RGB"}
    f = {c: v.copy() for c, v in m.items()}
    gen = np.zeros((4, 5), np.float16)
    gen[1, 1] = 0.3
    f["R"][1, 1] = 2.0                                          # inside the mask: allowed
    assert g.outside_changed(m, f, gen) == 0
    f["G"][3, 4] = np.float16(0.5) + np.float16(0.001)          # outside: counted
    assert g.outside_changed(m, f, gen) == 1
    f["B"][0, 0] = -0.0                                         # -0 is not +0's bits
    m["B"][0, 0] = 0.0
    assert g.outside_changed(m, f, gen) == 2
    assert g.outside_changed(m, f, None) == 3                   # no mask: every pixel is outside


def test_the_bootstrap_resamples_whole_shots_with_the_registered_seed():
    d = {"a": [0.1, 0.2], "b": [-0.3], "c": [0.0, 0.05, 0.1]}
    one, two = g.paired_bootstrap(d), g.paired_bootstrap(d)
    assert one == two
    assert abs(one[0] - np.mean([0.1, 0.2, -0.3, 0.0, 0.05, 0.1])) < 1e-12
    assert one[1] <= one[0] <= one[2]


def test_the_fill_arguments_differ_from_step_21_only_in_steps_solver_and_folder():
    base = g.prof.fill_args("09V", g.prof.BASE, g.prof.LORA)
    for v, want in g.VARIANTS.items():
        a = g.fill_args("09V", v)
        assert a[-2:] == ["--solver", want["solver"]]
        a = a[:-2]
        assert a[a.index("--steps") + 1] == str(want["steps"])
        assert a[a.index("--out") + 1].endswith(f"row33_{v}")
        diff = [i for i, (x, y) in enumerate(zip(a, base)) if x != y]
        want_diff = [a.index("--out") + 1] + ([a.index("--steps") + 1] if want["steps"] != 20 else [])
        assert len(a) == len(base) and diff == want_diff
