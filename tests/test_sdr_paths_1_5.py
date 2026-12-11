"""1.5 Step 8: the SDR paths (mix:v2) and the damage stage."""
from __future__ import annotations

import json
import sys
from pathlib import Path

import numpy as np
import pytest

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from pipeline import check_sdr_paths, damage, sdr_paths  # noqa: E402


def _scene(seed=0, shape=(48, 64)):
    rng = np.random.default_rng(seed)
    return (np.exp(rng.normal(0.0, 2.0, (*shape, 3))) * 0.3).astype(np.float32)


def test_log_encodings_put_grey_at_the_published_codes_and_rise():
    for name, want in check_sdr_paths.GREY_CODES.items():
        f = sdr_paths.LOG_ENCODINGS[name]
        assert abs(float(f(np.array([0.18]))[0]) - want) < 0.002, name
        v = f(np.geomspace(1e-4, 100.0, 200))
        assert np.all(np.diff(v) > 0), name


@pytest.mark.parametrize("gamut", ["rec2020", "awg3", "awg4", "rwg", "sgamut3cine"])
def test_white_stays_white_through_every_gamut(gamut):
    m = sdr_paths.rgb_to_rgb("rec709", gamut)
    assert np.allclose(m @ np.ones(3), np.ones(3), atol=1e-4)
    assert np.allclose(sdr_paths.rgb_to_rgb(gamut, "rec709") @ m, np.eye(3), atol=1e-5)


def _write_cube(path: Path, n: int, fn) -> None:
    lines = ['TITLE "test"', f"LUT_3D_SIZE {n}"]
    for b in range(n):
        for g in range(n):
            for r in range(n):
                lines.append(" ".join(f"{v:.6f}" for v in fn(np.array([r, g, b]) / (n - 1))))
    path.write_text("\n".join(lines) + "\n")


def test_cube_luts_read_red_fastest_and_interpolate(tmp_path):
    _write_cube(tmp_path / "id.cube", 5, lambda c: c)
    lut = sdr_paths.CubeLut.read(tmp_path / "id.cube")
    x = np.random.default_rng(1).random((10, 3)).astype(np.float32)
    assert np.allclose(lut.apply(x), x, atol=1e-6)
    _write_cube(tmp_path / "swap.cube", 9, lambda c: c[::-1])   # out = (b, g, r): catches a wrong axis order
    assert np.allclose(sdr_paths.CubeLut.read(tmp_path / "swap.cube").apply(x), x[:, ::-1], atol=1e-6)
    (tmp_path / "bad.cube").write_text("LUT_3D_SIZE 4\n0 0 0\n")
    with pytest.raises(ValueError):
        sdr_paths.CubeLut.read(tmp_path / "bad.cube")


def test_a_lut_path_goes_through_the_cameras_gamut_and_log(tmp_path):
    _write_cube(tmp_path / "id.cube", 17, lambda c: c)
    cfg = tmp_path / "luts.json"
    cfg.write_text(json.dumps({"luts": {"k1s1": {"file": str(tmp_path / "id.cube"), "encoding": "logc3", "gamut": "awg3",
                                                 "checked": "test"},
                                        "unchecked": {"file": str(tmp_path / "id.cube"), "encoding": "logc3", "gamut": "awg3"},
                                        "gone": {"file": str(tmp_path / "nope.cube"), "encoding": "logc3", "gamut": "awg3"}}}))
    luts = sdr_paths.load_lut_config(cfg)
    assert list(luts) == ["k1s1", "unchecked"]   # a missing file is skipped
    assert "lut:k1s1" in sdr_paths.available_paths(luts)
    assert "lut:unchecked" not in sdr_paths.available_paths(luts)   # not drawn until it passed its check
    lin = _scene(2)
    r = sdr_paths.draw_render(np.random.default_rng(0), luts=luts, paths=["lut:k1s1"], grade_probability=0.0,
                              codec_probability=0.0)
    r["render_ev"] = 0.0
    got = sdr_paths.render_codes(lin, r)
    want = np.clip(sdr_paths.logc3(np.einsum("...c,dc->...d", lin, sdr_paths.rgb_to_rgb("rec709", "awg3"))), 0, 1)
    assert np.allclose(got, want, atol=2e-3)


def test_bt2390_holds_the_mid_tones_and_lands_the_peak():
    # Under the knee (KS = 1.5 * PQ(100) / PQ(peak) - 0.5: about 19 nits from 1000, 9 from 4000) nothing moves.
    for peak, knee in ((1000.0, 15.0), (4000.0, 8.0)):
        x = np.geomspace(0.1, peak, 400)
        y = sdr_paths.bt2390_eetf(x, peak)
        assert np.all(np.diff(y) >= -1e-9)
        assert abs(y[-1] - 100.0) < 0.5
        assert np.allclose(y[x < knee], x[x < knee], rtol=1e-4)   # the PQ round trip
        assert np.all(y <= x * (1 + 1e-4))   # never brighter (beyond the PQ round trip)
    d = sdr_paths.path_bt2390(np.array([[[1.0, 1.0, 1.0], [3.0, 1.5, 0.3]]], np.float32))
    assert d.max() <= 1.0 and d[0, 0, 0] > 0.6   # diffuse white (203 nits) stays bright on a 100-nit display
    assert d[0, 1, 0] > d[0, 1, 1] > d[0, 1, 2]   # hue order kept under the tone map


def test_recipes_are_deterministic_serialisable_and_within_two_stops():
    pool = sdr_paths.available_paths()
    for seed in range(40):
        a = sdr_paths.draw_render(np.random.default_rng(seed), encoders=[])
        b = sdr_paths.draw_render(np.random.default_rng(seed), encoders=[])
        assert a == b and json.loads(json.dumps(a)) == a
        assert a["render_version"] == "mix:v2" and a["path"] in pool
        assert abs(a["render_ev"]) <= 2.0
        assert a["damage"]["codec"] in ("none", "jpeg")


@pytest.mark.parametrize("path", ["bt2390", "hable", "agx", "reinhard", "clip", "camera_log"])
def test_every_path_renders_an_8bit_frame_of_the_same_size(path):
    lin = _scene(3)
    r = sdr_paths.draw_render(np.random.default_rng(5), paths=[path], encoders=[], codec_probability=0.0)
    out = sdr_paths.apply_render(lin, r)
    assert out.shape == lin.shape and out.dtype == np.uint8
    assert out.max() == 255 or path == "camera_log"   # these scenes clip under every real curve


def test_rec2020_input_is_converted_first():
    lin = np.full((4, 4, 3), 0.18, np.float32)
    r = sdr_paths.draw_render(np.random.default_rng(0), paths=["clip"], grade_probability=0.0, codec_probability=0.0)
    r["render_ev"] = 0.0
    assert np.allclose(sdr_paths.render_codes(lin, r, primaries="rec2020"), sdr_paths.render_codes(lin, r), atol=1e-4)


def test_grades_keep_black_white_order_and_range():
    g = sdr_paths.draw_grade(np.random.default_rng(3))
    ramp = np.repeat(np.linspace(0, 1, 64, dtype=np.float32)[:, None], 3, axis=1)
    y = sdr_paths.apply_grade(ramp, g)
    assert y.min() >= 0.0 and y.max() <= 1.0
    assert np.all(np.diff(y.mean(axis=1)) >= -1e-6)


def test_damage_keeps_the_size_and_does_what_it_says():
    rng = np.random.default_rng(0)
    img = (rng.random((40, 60, 3)) * 255).astype(np.uint8)
    none = {"resize": 1.0, "sharpen": 0.0, "codec": "none"}
    assert np.array_equal(damage.apply_damage(img, none), img)
    soft = damage.apply_damage(img, {**none, "resize": 0.5, "resize_filter": "area"})
    assert soft.shape == img.shape and soft.astype(float).std() < img.astype(float).std()
    smooth = damage.apply_damage(soft, none)
    sharp = damage.apply_damage(soft, {**none, "sharpen": 1.0, "sharpen_radius": 1.5})
    assert np.abs(np.diff(sharp.astype(float), axis=1)).mean() > np.abs(np.diff(smooth.astype(float), axis=1)).mean()
    jpg = damage.apply_damage(img, {**none, "codec": "jpeg", "quality": 50})
    assert jpg.shape == img.shape and not np.array_equal(jpg, img)
    for seed in range(30):
        d = damage.draw_damage(np.random.default_rng(seed), encoders=["libx264"], codec_probability=1.0)
        assert d["codec"] in ("jpeg", "libx264")
        if d["codec"] == "libx264":
            assert damage.VIDEO_BPP_RANGE[0] <= d["bpp"] <= damage.VIDEO_BPP_RANGE[1]


@pytest.mark.skipif(not damage.available_encoders(), reason="no ffmpeg with libx264 / libx265")
def test_a_video_codec_round_trip_keeps_the_size_and_loses_detail():
    img = (np.random.default_rng(1).random((64, 96, 3)) * 255).astype(np.uint8)
    enc = damage.available_encoders()[0]
    out = damage.apply_damage(img, {"resize": 1.0, "sharpen": 0.0, "codec": enc, "bpp": 0.05})
    assert out.shape == img.shape and np.abs(out.astype(int) - img).mean() > 5


def test_the_builtin_checks_pass():
    assert all(ok for _, ok, _ in check_sdr_paths.builtin_checks())


def test_new_source_curve_labels_are_read_as_unknown_by_the_curvehead_vocabulary():
    # PR #109 review: mix:v2 records say "bt1886_shoulder", which the legacy readers rejected.
    import pytest
    pytest.importorskip("torch")
    from rudra.sdr2hdr import SOURCE_CURVES, source_curve_index, legacy_source_curve
    from pipeline import sdr_paths
    label = sdr_paths.source_curve_of({"path": "bt2390"})
    assert label == "bt1886_shoulder" and label not in SOURCE_CURVES
    assert legacy_source_curve(label) == "unknown" and source_curve_index(label) == 0
    assert source_curve_index("hable") == SOURCE_CURVES.index("hable")
