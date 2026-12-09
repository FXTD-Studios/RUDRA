"""Checklist row 22: the trim-pass emulator (pipeline/trim_pass.py) and its styles file. No data."""
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
from pipeline import trim_pass as tp  # noqa: E402

ANCH = (float(tp.pq(0.05)), float(tp.pq(20.0)), float(tp.pq(2000.0)))
TG = (float(tp.pq(0.01)), float(tp.pq(8.0)), float(tp.pq(90.0)), 1.5)


def test_pq_round_trip():
    nits = np.array([0.001, 0.1, 1.0, 100.0, 1000.0, 10000.0])
    assert np.allclose(tp.ipq(tp.pq(nits)), nits, rtol=1e-9)
    assert abs(float(tp.pq(10000.0)) - 1.0) < 1e-12


def test_the_curve_passes_through_its_three_anchors():
    y = tp.tone(np.array(ANCH), ANCH, TG)
    assert np.allclose(y, TG[:3], atol=1e-9)


def test_a_grey_ramp_stays_ordered_and_inside_the_codes():
    ramp = np.geomspace(0.01, 5000.0, 400)
    grey = np.repeat(ramp[:, None], 3, 1)
    c = tp.emulate(grey, ANCH, TG)
    assert c.min() >= 0.0 and c.max() <= 1.0
    assert np.all(np.diff(c[:, 1]) >= -1e-7)
    assert np.allclose(c[:, 0], c[:, 1], atol=1e-6) and np.allclose(c[:, 2], c[:, 1], atol=1e-6)


def test_hue_and_saturation_are_kept_below_white():
    px = np.array([[4.0, 1.0, 0.5]])                       # a dim, saturated BT.2020 colour
    c = tp.emulate(px, ANCH, TG)[0].astype(np.float64) ** 2.4
    want = px[0] @ tp.M2020_709.T
    assert np.all(want > 0)
    assert np.allclose(c / c.max(), want / want.max(), atol=2e-3)


def test_a_colour_over_white_keeps_its_hue_order_and_fits():
    px = np.array([[5000.0, 800.0, 100.0]])
    c = tp.emulate(px, ANCH, TG)[0]
    assert c.max() <= 1.0 and c[0] >= c[1] >= c[2]


def test_the_same_input_gives_the_same_output():
    rng = np.random.default_rng(0)
    img = rng.uniform(0, 3000, size=(8, 8, 3))
    assert np.array_equal(tp.emulate(img, ANCH, TG), tp.emulate(img.copy(), ANCH, TG))


def test_every_style_is_a_tone_curve_on_its_own_shot():
    s = tp.load_styles()
    assert len(s["styles"]) == 24 and set(s["law"]) >= {"a", "b"}
    for st in s["styles"]:
        assert tp.targets((st["x1"], st["x2"], st["x3"]), st, s["law"], s["y1_nits"]) is not None, st["shot"]
        assert not st["shot"].startswith(("Meridian", "Sol Levante"))


def test_anchors_read_every_pixel():
    a = np.full((4, 4), 10.0)
    b = np.full((4, 4), 10.0)
    b[0, 0] = 1000.0
    x1, x2, x3 = tp.anchors_of([a, b])
    assert abs(x3 - float(tp.pq(1000.0))) < 1e-12 and x1 <= x2 <= x3


def test_a_style_that_cannot_fit_is_refused():
    st = {"r": 0.5, "y3": 0.45, "n": 1.0}                    # target mid above the target top
    assert tp.targets(ANCH, st, {"a": 0.59, "b": 0.03}) is None
