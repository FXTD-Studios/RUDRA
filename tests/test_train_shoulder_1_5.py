"""1.5 Step 9: the learned shoulder's guarantees (tools/train_shoulder_1_5.py)."""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT))

import train_shoulder_1_5 as ts  # noqa: E402
import step9_baselines as b9  # noqa: E402


def test_no_candidate_moves_code_140_by_a_hundredth_of_a_stop():
    m = np.linspace(0.0, ts.SEL / 255.0, 200)
    for knee, stops in ts.CANDS:
        assert float(b9.shoulder(m, knee, stops).max()) < ts.MAX_BELOW


def test_the_fixed_shoulder_and_no_shoulder_are_candidates():
    assert tuple(ts.CANDS[ts.FIXED_I]) == b9.FIXED
    assert ts.CANDS[ts.PLAIN_I][1] == 0.0


def _model(gain_for_best: float, best: int, margin: float = 0.1):
    nf = len(ts.FEATURE_NAMES)
    W = np.zeros((nf + 1, len(ts.CANDS)))
    W[-1, best] = gain_for_best          # bias row: the same predicted gain for every shot
    return {"mean": [0.0] * nf, "std": [1.0] * nf, "W": W.tolist(), "margin_db": margin, "fixed_index": ts.FIXED_I}


def test_it_keeps_the_fixed_shoulder_unless_a_candidate_is_predicted_to_win_by_the_margin():
    feats = np.zeros(len(ts.FEATURE_NAMES))
    assert ts.predict_choice(_model(0.05, 3), feats)[0] == ts.FIXED_I
    i, gain = ts.predict_choice(_model(0.5, 3), feats)
    assert i == 3 and abs(gain - 0.5) < 1e-9


def test_features_have_their_names():
    rng = np.random.default_rng(1)
    fr = []
    for _ in range(2):
        m = rng.random((20, 30)).astype(np.float32)
        fr.append({"m": m, "sat": rng.random((20, 30)), "allclip": m > 0.98, "blob": 0.01, "edge": 0.7})
    assert ts.shot_features(fr).shape == (len(ts.FEATURE_NAMES),)


def test_the_cost_table_puts_the_true_shoulder_first():
    """A shot whose truth IS a candidate shoulder over BT.1886 scores that candidate best."""
    rng = np.random.default_rng(2)
    codes = rng.random((60, 80, 3)).astype(np.float32)
    m = codes.max(axis=-1)
    y = (np.power(codes, 2.4) @ b9.W709) * 100.0
    k = 40
    knee, stops = ts.CANDS[k]
    yt = y * 2 ** b9.shoulder(m, knee, stops)
    table, s = ts.cost_table([{"m": m, "y": y, "yt": yt}], np.random.default_rng(0))
    obj = 0.5 * (np.array(table["-3"]) + np.array(table["+3"]))
    assert abs(s) < 1e-6
    assert int(np.argmax(obj)) == k
