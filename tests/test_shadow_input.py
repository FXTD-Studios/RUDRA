import numpy as np
import pytest

from tools.t3.shadow_input import partitions
from tools.t3.shadow_fir import ShadowHistory, LUT, requantize
from tools.h0.fxtd_dev import select, summary


def test_local_support_and_release_failures():
    from tools.t3.shadow_fir import local_report

    same = dict(shipped=[np.zeros(1000)], candidate=[np.zeros(1000)])
    assert local_report(same, same, 1000, 0)["passed"]
    assert not local_report(same, same, 999, 0)["passed"]
    assert not local_report(same, dict(shipped=[], candidate=[]), 1000, 0)["complete"]
    worse = dict(same, candidate=[np.full(1000, .03)])
    assert local_report(worse, worse, 1000, 1)["failures"] == ["level", "motion", "release"]


def test_width_keeps_failures_even_with_missing_coverage():
    from tools.t3.fir_width import decision

    def arm():
        return dict(cuts=[], bands={"shadows": dict(result="PASS", pairs=1000)})

    local = dict(complete=True, failures=[], level_samples=1000, motion_pairs=1000, delayed=0)
    row = dict(shipped=arm(), candidate=arm(), local=local)
    assert decision(row)["verdict"] == "PASS"
    local.update(complete=False, motion_pairs=999, failures=["motion"])
    assert decision(row)["verdict"] == "INCOMPLETE"
    row["candidate"]["bands"]["shadows"]["result"] = "FAIL"
    assert decision(row)["verdict"] == "FAIL"
    local.update(failures=["level"], delayed=1)
    assert decision(row)["failures"] == ["shadows", "level", "release"]


def test_partition_handles_changed_contributors():
    a = np.full((4, 4, 3), 10000, np.uint16)
    b = a.copy()
    b[0, 0, 0] += 1
    b[0, 2, 1] -= 257
    b[2, 0, 2] += 258
    masks = partitions(a, b, (2, 2))
    assert masks["identical"].tolist() == [[False, False], [False, True]]
    assert masks["within_one"].tolist() == [[True, True], [False, False]]
    assert masks["over_one"].tolist() == [[False, False], [True, False]]
    assert np.all(sum(m.astype(int) for m in masks.values()) == 1)


@pytest.mark.parametrize("fps", [24, 30, 60])
def test_static_steps_ramps_reversals_and_release(fps):
    h = ShadowHistory()
    levels = np.r_[np.zeros(fps), np.full(fps, .3), np.linspace(.3, -.1, fps),
                   np.linspace(-.1, .3, fps), np.zeros(fps)]
    light = np.array([[[1., .8, .4]]])
    code = np.full(light.shape, 6000, np.uint16)
    result = np.array([h.apply(light*2**v, code) for v in levels])
    np.testing.assert_allclose(result[..., 1], result[..., 0]*.8)
    actual = np.log2(result[:, 0, 0, 0])
    np.testing.assert_allclose(actual[2:], np.convolve(levels, np.ones(3)/3, mode="valid"), atol=1e-12)
    for first in (fps, 4*fps):
        assert np.max(np.abs(actual[first+2:first+fps]-levels[first])) <= .01
    h = ShadowHistory()
    for i, value in enumerate(levels):
        frame = light*2**value
        np.testing.assert_array_equal(h.apply(frame, code+i), frame)
    np.testing.assert_array_equal(h.apply(light*1.2, code+i, cut=True), light*1.2)


def test_pulse_guard_and_unchanged_pq_codes():
    a = LUT[np.full((1, 5, 3), 12500)]
    code = np.repeat(np.array([0, 1000, 5000, 64*257, 65535], np.uint16)[None, :, None], 3, axis=2)
    h = ShadowHistory()
    h.apply(a, code)
    h.apply(a, code)
    b = a*2**.2
    out = h.apply(b, code)
    np.testing.assert_allclose(out[:, 2], a[:, 2]*2**(.2/3))
    np.testing.assert_array_equal(out[:, [0, 1, 3, 4]], b[:, [0, 1, 3, 4]])
    np.testing.assert_array_equal(h.apply(a*2, code), a*2)
    np.testing.assert_array_equal(requantize(a, a), a)


def test_h8_selection_and_support_guards():
    rows = [dict(scene_id="a", split="val", frame_index=i) for i in [4, 2, 1]]
    assert select(rows)[0]["frame_index"] == 2
    with pytest.raises(ValueError):
        select(rows+[dict(scene_id="a", split="train")])
    assert not summary([])["qualified"]


@pytest.mark.parametrize("delay", [2, 3])
def test_lag_limit_and_unstable_endpoint(delay):
    from tools.t3.fir_lag import response

    base = np.ones(96)
    base[:30] = 0
    filtered = base.copy()
    filtered[30:30+delay] = 0
    result = response(base, filtered, 30)
    assert result["extra"] == delay
    assert result["passed"] == (delay <= 2)
    base[-1] = 1.1
    unstable = response(base, base, 30)
    assert not unstable["stable"] and not unstable["passed"]


def test_h8_requires_enough_independent_shots_and_colour_coverage():
    def arm(error):
        return dict(primary=dict(pixels=50, mae_median=error),
                    raw_pu={k: dict(db=35.) for k in ("-3", "0", "3")},
                    contrast_error_p95_stops=.1, median_itp_hue_degrees=1.,
                    median_colour_only_de_itp=2.)

    rows = [dict(bt1886_shoulder=arm(1.), agx=arm(.7), aces=arm(.8)) for _ in range(8)]
    assert summary(rows)["qualified"]
    rows[0]["bt1886_shoulder"]["primary"]["pixels"] = 49
    assert not summary(rows)["qualified"]
    rows[0]["bt1886_shoulder"]["primary"]["pixels"] = 50
    rows[0]["agx"]["median_colour_only_de_itp"] = None
    assert not summary(rows)["qualified"]
