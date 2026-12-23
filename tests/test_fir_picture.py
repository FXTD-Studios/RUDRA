import numpy as np
import pytest

from tools.t3.fir_picture import diagnostics, evaluate


def arm():
    return {"fits": 9, "pu_-3ev": 40., "pu_+3ev": 35., "trail_p95": .12,
            "cuts": [], "bands": {"shadows": dict(pairs=1000, result="PASS"),
                                   "clipped": dict(pairs=5000, result="FAIL")}}


def test_diagnostics_keep_fit_out_of_absolute_error():
    v = diagnostics([np.array([[1., 4.], [.5, 2.], [2., 2.]])])
    assert v["mae"] == v["low_mae"] == v["high_mae"] == 1.
    assert v["median"] == -1.
    assert v["fitted_mae"] == 0.
    v = diagnostics([np.empty((3, 0))])
    assert v["n"] == 0 and v["mae"] is None


@pytest.mark.parametrize("key, delta", [("pu_-3ev", -.11), ("pu_+3ev", -.11), ("trail_p95", .021)])
def test_new_failures_survive_coverage_gaps(key, delta):
    a, b = arm(), arm()
    assert evaluate(a, b, 0)["verdict"] == "PASS"
    b["fits"] = 8
    assert evaluate(a, b, 0)["verdict"] == "INCOMPLETE"
    b[key] += delta
    assert evaluate(a, b, 0) == dict(verdict="FAIL", failures=[key])


def test_missing_support_and_release():
    a, b = arm(), arm()
    for x in (a, b):
        x["bands"]["shadows"].update(result="NOT_MEASURED", pairs=900)
    assert evaluate(a, b, 0)["verdict"] == "INCOMPLETE"
    assert evaluate(a, b, 1)["verdict"] == "FAIL"
    b["bands"]["shadows"]["pairs"] -= 1
    assert evaluate(a, b, 0)["verdict"] == "FAIL"


def test_alignment_detects_planted_shift():
    from tools.t3.shadow_alignment import centered, shifts

    clean = np.random.default_rng(991).integers(0, 256, (16, 16, 3), dtype=np.uint8)
    assert centered(shifts(clean, clean))
    for index, (axis, offset) in enumerate(((0, -1), (0, 1), (1, -1), (1, 1)), 1):
        moved = shifts(clean, np.roll(clean, offset, axis=axis))
        assert not centered(moved)
        assert moved[index] == 0
    assert not centered(shifts(clean*0, clean*0))


def test_reference_clipping_fails_before_scoring(tmp_path, monkeypatch):
    from tools.t3 import fir_picture

    monkeypatch.setattr(fir_picture, "MANIFEST", tmp_path/"manifest")
    meta = tmp_path/"meta"
    meta.mkdir()
    (meta/"sample.json").write_text('{"clipped_fraction":0.00001}')
    result = fir_picture.measure(("example", dict(sdr_frames=["sample.png"]), dict(look="aces2")))
    assert result["verdict"] == "FAIL"
    assert result["clipped_frames"] == ["sample"]
    assert "candidate" not in result
