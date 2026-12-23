"""1.5 Step 16: exact inverses of the open SDR curves, and the SDR-only detector (tools/step16_*.py)."""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np
import pytest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))

import step16_curves as sc  # noqa: E402
from pipeline import sdr_paths  # noqa: E402

OCIO = sc.ocio_ok()


def _recipe(path, params=None, oetf="bt1886", ev=0.0):
    return {"render_version": "mix:v2", "path": path, "params": params or {}, "render_ev": ev, "grade": None,
            "oetf": oetf, "damage": {}}


def _scene():
    """Grey ramp over 20 stops plus saturated colours: scene-linear Rec.709, white 1.0."""
    g = np.exp2(np.linspace(-10.0, 10.0, 801))
    grey = np.stack([g, g, g], -1)
    cols = np.array([[1.0, 0.3, 0.1], [0.2, 0.9, 0.3], [0.15, 0.25, 1.0], [1.0, 0.85, 0.4]])
    col = (g[:, None, None] * cols[None]).reshape(-1, 3)
    return np.concatenate([grey, col])[None].astype(np.float32)


CASES = [("clip", {}, "bt1886"), ("reinhard", {"white": 7.3}, "srgb"), ("reinhard", {"white": 15.0}, "bt1886"),
         ("hable", {"white": 4.4}, "bt1886"), ("hable", {"white": 12.1}, "srgb"), ("agx", {"contrast": 0.83}, "srgb"),
         ("agx", {"contrast": 1.2}, "bt1886"), ("camera_log", {"contrast": 1.1}, "bt1886"),
         ("bt2390", {"master_peak": 1000.0}, "bt1886"), ("bt2390", {"master_peak": 4000.0}, "bt1886")]


@pytest.mark.parametrize("path,params,oetf", CASES)
def test_inverse_is_exact_where_the_curve_keeps_information(path, params, oetf):
    lin = _scene()
    rec = _recipe(path, params, oetf, ev=0.37)
    codes = sdr_paths.render_codes(lin, rec)                      # float, before 8 bits
    back = sc.invert(codes, sc.candidate_of_recipe(rec))
    want = lin * 2.0 ** 0.37
    m = codes.max(-1)
    # where no channel is at 0 or 1 (no information lost) the inverse returns the light exactly
    ok = (codes.min(-1) > 1e-4) & (m < 0.999)
    if path == "bt2390":                                           # max(R,G,B): only the max channel must be below 1
        ok = (codes.min(-1) > 1e-4) & (m < 0.999)
    err = np.abs(np.log2(np.maximum(back[ok], 1e-12)) - np.log2(want[ok]))
    assert ok.sum() > 300
    assert err.max() < 2e-3, (path, float(err.max()))


@pytest.mark.skipif(not OCIO, reason="PyOpenColorIO with the ACES built-in configs")
@pytest.mark.parametrize("path", ["aces1", "aces2"])
def test_aces_inverse_round_trips_on_greys(path):
    g = np.exp2(np.linspace(-6.0, 3.0, 200))
    lin = np.stack([g, g, g], -1)[None].astype(np.float32)
    codes = sdr_paths.render_codes(lin, _recipe(path))
    back = sc.invert(codes, sc.candidate_of_recipe(_recipe(path)))
    ok = (codes.max(-1) < 0.98) & (codes.min(-1) > 0.02)
    err = np.abs(np.log2(back[ok].mean(-1)) - np.log2(lin[ok].mean(-1)))
    assert ok.sum() > 100 and np.median(err) < 0.02, float(np.median(err))


@pytest.mark.parametrize("c", [c for c in sc.candidates() if c["curve"] not in ("aces1", "aces2")], ids=sc.candidate_id)
def test_every_inverse_is_continuous_and_monotone(c):
    codes = np.linspace(0.0, 1.0, 4097)[:, None].repeat(3, 1)
    y = sc.invert(codes, c)[:, 1].astype(np.float64)
    assert np.all(np.isfinite(y))
    assert np.all(np.diff(y) >= -1e-7)
    jumps = np.diff(np.log2(np.maximum(y[512:4080], 1e-9)))  # codes 32-254: the top code is steep for curves that flatten into white
    assert jumps.max() < 0.05                                      # no step anywhere above the first codes


def test_candidate_ids_round_trip():
    for c in sc.candidates():
        assert sc.parse_candidate(sc.candidate_id(c)) == {**c, "param": c["param"]}


def test_equivalence_rules():
    clip = {"curve": "clip", "param": None, "oetf": "bt1886"}
    bt = {"curve": "bt1886", "param": None, "oetf": "bt1886"}
    assert sc.detection_right(bt, clip) and sc.near_white_stops(bt, clip) == 0.0
    h4, h16 = ({"curve": "hable", "param": w, "oetf": "bt1886"} for w in (4.0, 16.0))
    assert sc.detection_right(h4, h16)                            # the right curve, whatever the white
    sh = {"curve": "shoulder", "param": None, "oetf": "bt1886"}
    assert not sc.detection_right(sh, h16) or sc.near_white_stops(sh, h16) <= sc.EQUIV_STOPS


# ------------------------------------------------------------------------------------------------ detector
import step16_source_curve as sd  # noqa: E402


def _codes(seed=0):
    rng = np.random.default_rng(seed)
    return np.clip(rng.random((90, 160, 3)) ** 2, 0, 1).astype(np.float32)


def test_features_are_finite_complete_and_deterministic():
    a, b = sd.frame_features(_codes()), sd.frame_features(_codes())
    assert set(a) == set(sd.FEATURES) and a == b
    assert all(np.isfinite(v) for v in a.values())
    flat = sd.frame_features(np.zeros((20, 20, 3), np.float32))   # nothing near white, all black
    assert all(np.isfinite(v) for v in flat.values()) and flat["has_nw"] == 0.0


def test_a_hard_clip_piles_up_at_255_and_a_shoulder_does_not():
    g = np.exp2(np.linspace(-6, 4, 400))[None, :, None].repeat(50, 0).repeat(3, 2).astype(np.float32)
    clip = sdr_paths.render_codes(g, _recipe("clip"))
    reinhard = sdr_paths.render_codes(g, _recipe("reinhard", {"white": 16.0}))
    q = lambda c: np.rint(c * 255) / 255
    assert sd.frame_features(q(clip))["pile255"] > sd.frame_features(q(reinhard))["pile255"] + 2


def _toy_detector(threshold):
    k = len(sd.FEATURES)
    W = np.zeros((2, k)); W[0, sd.FEATURES.index("pile255")] = 3.0; W[1, sd.FEATURES.index("pile255")] = -3.0
    return sd.Detector({"features": list(sd.FEATURES), "mean": [0.0] * k, "std": [1.0] * k, "W": W.tolist(),
                        "b": [0.0, 0.0], "threshold": threshold,
                        "classes": [{"key": "clip", "curve": "clip", "candidate": "clip", "label": "plain clip"},
                                    {"key": "hable", "curve": "hable", "candidate": "hable:8", "label": "Hable"}]})


def test_detector_decides_explains_and_falls_back_to_the_shoulder():
    f = sd.frame_features(_codes())
    f["pile255"] = 2.0
    d = _toy_detector(0.5).decide(f)
    assert d["candidate"] == "clip" and not d["fallback"] and "pile-up at 255" in d["reason"]
    f["pile255"] = 0.01                                          # 50/50: under the threshold
    d = _toy_detector(0.6).decide(f)
    assert d["fallback"] and d["candidate"] == "shoulder" and "BT.1886 shoulder" in d["reason"]
    assert _toy_detector(0.6).decide(f) == d                     # same input, same output


def test_softmax_fit_is_deterministic():
    rng = np.random.default_rng(1)
    X = rng.normal(size=(200, 5)); y = (X[:, 0] > 0).astype(int)
    W1, b1 = sd._softmax_fit(X, y, 2, 1e-2)
    W2, b2 = sd._softmax_fit(X, y, 2, 1e-2)
    assert np.array_equal(W1, W2) and np.array_equal(b1, b2)
    assert ((X @ W1.T + b1).argmax(1) == y).mean() > 0.95


def test_collect_refuses_the_test_split():
    with pytest.raises(SystemExit):
        sd.main(["collect", "--split", "test"])
