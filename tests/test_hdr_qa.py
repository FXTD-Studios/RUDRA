"""The HDR QA reference meter (2.0 milestone M1, docs/roadmap/RUDRA_HDR_QA_SPEC.md) on synthetic frames with a known
answer. These test that the meter measures correctly. They are not evidence of image quality on real footage, and no
quality claim may cite them.
"""
import json
import re
import sys
from pathlib import Path

import numpy as np
import pytest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))

from rudra.delivery import metadata  # noqa: E402
from rudra.qa import hdr_qa  # noqa: E402
from rudra.qa.hdr_qa import Encoding, QaMeter, format_markdown, load_config  # noqa: E402

ENC = Encoding("rec709", 203.0, "scene")        # inside P3-D65 and Rec.2020 by construction
ENC2020 = Encoding("rec2020", 203.0, "scene")   # the Step 10 meter's own primaries, and for gamut excursions
H, W = 128, 128
# A fixed, tiny per-pixel variation, so a render has no flat plateau at its maximum (which the meter would rightly flag).
JITTER = (1.0 + 1e-3 * np.random.default_rng(99).random((H, W, 1))).astype(np.float32)


def codes_of(seed: int) -> np.ndarray:
    """Codes 1..255 in every channel, in 4 x 4 blocks, so every band holds a few hundred pixels and the texture
    between blocks leaves room, away from clipped blocks, for the structure measure."""
    small = np.random.default_rng(seed).integers(1, 256, (H // 4, W // 4, 3), dtype=np.uint8)
    return np.repeat(np.repeat(small, 4, axis=0), 4, axis=1)


def grey_texture(seed: int, fine: float = 8.0) -> np.ndarray:
    """A neutral picture inside the structure measure's codes (16..249): smooth levels from about 30 to 220, as a
    picture has, with fine texture of `fine` codes on top."""
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float64)
    smooth = 125 + 95 * np.sin(2 * np.pi * xx / W + seed) * np.cos(2 * np.pi * 0.75 * yy / H)
    fine_t = np.random.default_rng(seed).normal(0, fine, (H, W))
    c = np.clip(np.round(smooth + fine_t), 20, 239).astype(np.uint8)
    return np.repeat(c[..., None], 3, axis=2)


def linear_of(codes: np.ndarray) -> np.ndarray:
    """The source's own light through BT.1886 (gamma 2.4), 1.0 = diffuse white."""
    return ((codes.astype(np.float32) / 255.0) ** 2.4).astype(np.float32)


def render_of(codes: np.ndarray) -> np.ndarray:
    """A stand-in render: a smooth curve of the codes, 1.0 = diffuse white. Not RUDRA's reconstruction."""
    return ((codes.astype(np.float32) / 255.0) ** 2.4 * 4.0 * JITTER[: codes.shape[0], : codes.shape[1]]).astype(
        np.float32)


def band_mask(codes: np.ndarray, band: str) -> np.ndarray:
    top = codes.max(axis=2)
    lo = {"shadows": (1, 64), "midtones": (64, 192), "highlights": (192, 250), "clipped": (250, 256)}[band]
    return (top >= lo[0]) & (top < lo[1])


def run(frames, enc=ENC, **kw) -> dict:
    m = QaMeter(enc, cuts=kw.pop("cuts", [0]), mastering_peak_nits=kw.pop("peak", None),
                source_transfer=kw.pop("source_transfer", "gamma24"),
                source_primaries=kw.pop("source_primaries", "rec709"))
    declared = kw.pop("declared", None)
    for i, f in enumerate(frames):
        rgb, src = f if isinstance(f, tuple) else (f, None)
        m.add(rgb, frame_number=i, source_codes=src, **kw)
    return m.report(declared)


def check(r: dict, cid: str) -> dict:
    return next(c for c in r["checks"] if c["id"] == cid)


def test_a_still_sequence_has_no_flicker_in_any_band():
    c = codes_of(1)
    r = run([(render_of(c), c)] * 10)
    for band in hdr_qa.BANDS:
        v = r["measured"]["temporal"]["still_pixel_flicker"][band]
        assert v["pixels"] >= 1000, band
        assert v["p95"] <= 0.001 and v["max"] == 0.0, band
        assert check(r, f"temporal.still_p95.{band}")["verdict"] == "PASS"
    assert r["verdict"] == "PASS" and r["complete"] is True


def test_a_pulse_on_still_midtones_is_found_in_that_band_only():
    c = codes_of(2)
    base = render_of(c)
    pulsed = base.copy()
    pulsed[band_mask(c, "midtones")] *= np.float32(2 ** 0.2)
    frames = [(base, c)] * 5 + [(pulsed, c)] + [(base, c)] * 4
    r = run(frames)
    flick = r["measured"]["temporal"]["still_pixel_flicker"]
    assert abs(flick["midtones"]["max"] - 0.2) < 1e-4
    assert flick["midtones"]["p95"] == pytest.approx(0.201, abs=0.002)
    assert check(r, "temporal.still_p95.midtones")["verdict"] == "FAIL"
    for band in ("shadows", "highlights", "clipped"):
        assert flick[band]["max"] == 0.0, band
        assert check(r, f"temporal.still_p95.{band}")["verdict"] == "PASS"
    assert r["verdict"] == "FAIL"


def test_the_clipped_band_is_the_step10_gate_meter_exactly():
    step10 = pytest.importorskip("step10_flicker")
    rng = np.random.default_rng(3)
    c = codes_of(3)
    gate, frames = step10.Meter(), []
    for i in range(12):
        ci = c.astype(np.int16) + rng.integers(-3, 4, c.shape)           # some pixels move 3 codes: not still
        ci = np.clip(ci, 0, 255).astype(np.uint8)
        rgb = render_of(ci) * (2.0 ** rng.normal(0, 0.03, (H, W, 1))).astype(np.float32)
        gate.add(ci, rgb)
        frames.append((rgb, ci))
    m = QaMeter(ENC2020, cuts=[0])
    for i, (rgb, ci) in enumerate(frames):
        m.add(rgb, frame_number=i, source_codes=ci)
    np.testing.assert_array_equal(m.bands["clipped"].hist, gate.hist)
    assert m.bands["clipped"].quantile(0.95) == gate.p95()[0]
    assert m.bands["clipped"].n == gate.p95()[1] > 1000


def test_a_cut_resets_the_comparison():
    a, b = codes_of(4), codes_of(5)
    frames = [(render_of(a), a)] * 5 + [(render_of(b) * np.float32(8.0), b)] * 5
    detected = run(frames, cuts=None)
    assert detected["measured"]["temporal"]["cuts"] == {"from": "detected", "frames": [0, 5]}
    assert detected["measured"]["temporal"]["exposure_change"]["max"] == pytest.approx(0.0, abs=1e-6)
    forced = run(frames, cuts=[0])
    assert forced["measured"]["temporal"]["exposure_change"]["max"] > 2.5   # the 3-stop jump is compared


def test_invalid_values_fail_with_their_counts():
    c = codes_of(6)
    bad = render_of(c)
    bad[0, 0, 0], bad[0, 1, 1], bad[0, 3, 0] = np.nan, np.inf, -np.inf
    bad[0, 2] = (-0.3, -0.3, 0.05)               # negative luminance: no light can be this
    r = run([render_of(c), bad])
    t = r["measured"]["invalid"]["totals"]
    assert (t["nan"], t["inf"], t["negative_luminance"], t["negative_stored"]) == (1, 2, 1, 2)
    for k in ("nan", "inf", "negative_luminance"):
        assert check(r, f"invalid.{k}")["verdict"] == "FAIL"
    assert r["measured"]["invalid"]["frames"]["nan"] == [1]


def test_a_colour_outside_the_stored_gamut_is_counted_not_failed():
    from rudra.delivery import colorspace
    ap0 = np.array([[0.05, 0.6, 0.05]], np.float32)               # inside AP0, outside AP1
    ap1 = colorspace.convert(ap0, "ap0", "ap1")[0]
    assert ap1.min() < 0                                          # the precondition
    rgb = np.full((H, W, 3), 0.18, np.float32)
    rgb[:8] = ap1
    r = run([rgb], enc=Encoding("ap1", 203.0, "scene"))
    t = r["measured"]["invalid"]["totals"]
    assert t["negative_stored"] >= 8 * W and t["negative_luminance"] == 0 and t["outside_ap0"] == 0
    assert check(r, "invalid.negative_luminance")["verdict"] == "PASS"


def test_below_the_clip_a_block_is_still_only_when_every_source_pixel_is():
    cfg = load_config()
    cfg["temporal_analysis_width"] = 64                          # 2 x 2 blocks
    c = np.full((H, W, 3), 128, np.uint8)
    moved = c.copy()
    moved[0, 0] += 1
    moved[0, 1] -= 1                                              # the block's average code is unchanged
    out = render_of(c)
    out_moved = out.copy()
    out_moved[0, :2] *= np.float32(2.0)                           # and the render answers that change
    m = QaMeter(ENC, cfg, cuts=[0])
    for i, (cc, rr) in enumerate([(c, out), (moved, out_moved), (moved, out_moved)]):
        m.add(rr, frame_number=i, source_codes=cc)
    v = m.report()["measured"]["temporal"]["still_pixel_flicker"]["midtones"]
    assert v["max"] == 0.0                                        # the block that moved is not counted as still
    assert v["pixels"] == 64 * 64 - 1 + 64 * 64                    # every other block, both comparisons


def test_a_wide_render_is_measured_in_time_at_the_gates_width():
    cfg = load_config()
    cfg["temporal_analysis_width"] = 64
    c = codes_of(12)
    m = QaMeter(ENC, cfg, cuts=[0])
    for i in range(3):
        m.add(render_of(c), frame_number=i, source_codes=c)
    r = m.report()
    assert r["measured"]["temporal"]["analysis_size"] == [64, 64]
    total = sum(v["pixels"] for v in r["measured"]["temporal"]["still_pixel_flicker"].values())
    assert total <= 2 * 64 * 64                                   # 2 comparisons of a 64 x 64 frame at most
    assert r["measured"]["gamut"]["outside_rec709_max_pct"] == 0.0   # the rest stays at full size


def test_a_missing_frame_number_and_a_size_change_fail():
    c = codes_of(7)
    m = QaMeter(ENC, cuts=[0])
    for n in (10, 11, 12, 14):
        m.add(render_of(c), frame_number=n)
    m.add(render_of(c)[:64], frame_number=15)
    r = m.report()
    assert r["measured"]["integrity"]["missing_frames"] == [13]
    assert check(r, "integrity.missing_frames")["verdict"] == "FAIL"
    assert r["measured"]["integrity"]["size_mismatch_frames"] == [4]
    assert check(r, "integrity.size_mismatch")["verdict"] == "FAIL"


def test_gamut_counts_pixels_outside_p3_and_ignores_dark_noise():
    rgb = np.full((H, W, 3), 0.5, np.float32)            # neutral grey: inside every gamut
    rgb[:16, :, :] = (0.0, 1.0, 0.0)                     # Rec.2020 green: outside P3-D65 and Rec.709
    rgb[16:32, :, :] = (0.0, 1e-4, 0.0)                  # the same hue below the floor: not judged
    r = run([rgb], enc=ENC2020)
    g = r["measured"]["gamut"]
    assert g["outside_p3d65_max_pct"] == pytest.approx(100 * 16 / H)
    assert g["outside_rec709_max_pct"] == pytest.approx(100 * 16 / H)
    assert g["outside_rec2020_max_pct"] == 0.0
    assert check(r, "gamut.outside_p3d65")["verdict"] == "REVIEW"       # 12.5 % > 1 %


def test_maxcll_and_maxfall_are_the_products_own():
    frames = [render_of(codes_of(s)) * np.float32(1 + s) for s in range(4)]
    r = run(frames)
    stats = [metadata.analyze_frame(f * np.float32(203.0), index=i) for i, f in enumerate(frames)]
    assert (r["measured"]["luminance"]["maxcll"], r["measured"]["luminance"]["maxfall"]) == \
        metadata.maxcll_maxfall(stats)


def test_declared_metadata_is_checked_only_when_comparable():
    frames = [render_of(codes_of(8))]
    cll, fall = run(frames)["measured"]["luminance"]["maxcll"], run(frames)["measured"]["luminance"]["maxfall"]
    ok = run(frames, declared={"maxcll": cll + 1, "maxfall": fall, "referred": "scene"})
    assert check(ok, "metadata.maxcll")["verdict"] == "PASS"
    bad = run(frames, declared={"maxcll": cll * 1.2 + 5, "maxfall": fall, "referred": "scene"})
    assert check(bad, "metadata.maxcll")["verdict"] == "FAIL" and bad["verdict"] == "FAIL"
    other = run(frames, declared={"maxcll": 1000, "maxfall": 400, "referred": "display"})
    assert not [c for c in other["checks"] if c["id"].startswith("metadata.")]
    assert other["measured"]["metadata"]["maxcll"]["comparable"] is False


def test_provenance_shares_and_the_words_for_inferred_pixels():
    c = codes_of(9)
    cls = np.zeros((H, W), np.uint8)
    cls[:32] = 1
    cls[32:48] = 2
    cls[48:56] = 3
    cls[56:60] = 4
    conf = np.ones((H, W), np.float32)
    conf[32:48], conf[48:56], conf[56:60] = 0.8, 0.4, 0.0
    m = QaMeter(ENC, cuts=[0])
    m.add(render_of(c), frame_number=0, source_codes=c, pixel_class=cls, confidence=conf)
    r = m.report()
    share = r["inferred"]["class_share"]
    assert sum(share.values()) == pytest.approx(1.0)
    assert share["estimated"] == pytest.approx(8 / H) and share["generated"] == pytest.approx(4 / H)
    assert r["inferred"]["share"] == pytest.approx(12 / H)
    assert r["estimated"]["mean_confidence_changed"] == pytest.approx((16 * 0.8 + 8 * 0.4 + 4 * 0.0) / 28)
    md = format_markdown(r)
    assert hdr_qa.WORDS_GENERATED[1:] in md and hdr_qa.WORDS_ESTIMATED in md
    assert not re.search(r"(?<!not )\brecovered\b", md), "inferred pixels are never called recovered"
    assert not re.search(r"(?<!not )\brecovered\b", json.dumps(r))


def test_an_unknown_encoding_is_refused_not_assumed():
    for bad in (("srgb", 203.0, "scene"), ("rec709", 0.0, "scene"), ("rec709", 203.0, "video")):
        with pytest.raises(ValueError):
            Encoding(*bad)


def test_too_few_pixels_or_no_source_is_not_measured_and_incomplete():
    c = np.full((H, W, 3), 128, np.uint8)               # mid-tones only
    r = run([(render_of(c), c)] * 3)
    assert check(r, "temporal.still_p95.shadows")["verdict"] == "NOT_MEASURED"
    assert check(r, "temporal.still_p95.midtones")["verdict"] == "PASS"
    assert r["verdict"] == "PASS" and r["complete"] is False
    no_source = run([render_of(c)] * 3)
    assert {check(no_source, f"temporal.still_p95.{b}")["verdict"] for b in hdr_qa.BANDS} == {"NOT_MEASURED"}
    assert no_source["complete"] is False and no_source["source"]["present"] is False
    assert any(x["kind"] == "missing_input" for x in no_source["not_measured"])


def test_every_limit_names_its_source():
    raw = json.loads((REPO / "configs" / "qa_hdr_report.json").read_text(encoding="utf-8"))
    for k, v in raw.items():
        if not k.startswith("_"):
            assert v.get("source") and v.get("reason"), k
    cfg = load_config()
    assert cfg["flicker_still_p95_max_stops"] == 0.10 and cfg["clip_code"] == 250 and cfg["still_codes_clipped"] == 2


def test_the_command_line_writes_both_reports_and_never_overwrites(tmp_path):
    cv2 = pytest.importorskip("cv2")
    from rudra.delivery.exr import write_exr
    render, src = tmp_path / "render", tmp_path / "src"
    render.mkdir()
    src.mkdir()
    c = codes_of(10)
    for i in range(4):
        write_exr(render / f"shot_{i + 1001:06d}.exr", render_of(c), half=True,
                  reconstruction_mask=np.zeros((H, W), np.float32))
        cv2.imwrite(str(src / f"f_{i:04d}.png"), c[..., ::-1])
    out = tmp_path / "qa"
    args = [str(render), "--primaries", "rec2020", "--unit-nits", "203", "--referred", "scene",
            "--source-dir", str(src), "--out", str(out), "--cuts", "0",
            "--source-transfer", "gamma24", "--source-primaries", "rec709"]
    assert hdr_qa.main(args) == 0
    r = json.loads((out / "qa_report.json").read_text(encoding="utf-8"))
    assert r["schema"] == "rudra.hdr_qa" and r["version"] == 2 and r["render"]["frames"] == 4
    assert r["measured"]["integrity"]["missing_count"] == 0 and r["source"]["present"] is True
    assert r["inferred"]["reconstructed_mask_share_mean"] == 0.0
    assert r["measured"]["temporal"]["source_relative_exposure"]["comparisons"] == 3
    assert (out / "qa_report.md").read_text(encoding="utf-8").startswith("# HDR QA report")
    assert hdr_qa.main(args) == 2      # never overwritten


# ---- M4: source-relative exposure flicker, and structure and detail against the source ----------------------------


def test_a_fade_in_the_source_is_not_flicker():
    c = grey_texture(20)
    frames = []
    for k in range(8):
        ck = np.round(c.astype(np.float32) * 0.9 ** k).astype(np.uint8)   # the scene itself fades
        frames.append((linear_of(ck) * np.float32(2.0), ck))               # and the render follows it
    r = run(frames)
    rel = r["measured"]["temporal"]["source_relative_exposure"]
    assert rel["comparisons"] == 7 and rel["p95"] < 0.01
    assert r["measured"]["temporal"]["exposure_change"]["max"] > 0.3     # the plain change sees the fade
    assert check(r, "temporal.source_relative_exposure")["verdict"] == "PASS"


def test_a_pulse_the_source_does_not_have_is_flagged():
    c = grey_texture(21)
    base = linear_of(c)
    frames = [(base, c)] * 4 + [(base * np.float32(2 ** 0.3), c)] + [(base, c)] * 3
    r = run(frames)
    rel = r["measured"]["temporal"]["source_relative_exposure"]
    # the product's exposure floor (2^-10 of diffuse white, rudra/video.py) damps the darkest cells a little
    assert rel["max"] == pytest.approx(0.3, abs=0.01) and rel["max_frame"] in (4, 5)
    assert check(r, "temporal.source_relative_exposure")["verdict"] == "REVIEW"   # provisional: never FAIL


def test_detail_follows_the_source_whatever_the_curve_or_exposure():
    import cv2
    c = grey_texture(22)
    for gain in (1.0, 4.0):
        r = run([(linear_of(c) * np.float32(gain), c)])
        st = r["measured"]["structure"]
        assert st["detail_ratio"]["median"] == pytest.approx(1.0, abs=1e-3)
        assert st["correlation"]["min"] > 0.999
    # a different tone curve (the render's own, not the source's) changes nothing either
    curved = (linear_of(c) ** np.float32(1.3)).astype(np.float32)
    st = run([(curved, c)])["measured"]["structure"]
    assert st["detail_ratio"]["median"] == pytest.approx(1.0, abs=1e-3)   # the fitted curve takes the 1.3 in
    blur = cv2.GaussianBlur(linear_of(c), (0, 0), 1.5)
    r = run([(blur, c)])
    assert r["measured"]["structure"]["detail_ratio"]["min"] < 0.85
    assert check(r, "structure.detail_lost")["verdict"] == "REVIEW"


def test_added_noise_is_more_detail_and_less_correlation():
    c = grey_texture(23, fine=4.0)                                     # low-contrast texture
    noisy = linear_of(c) * (2.0 ** np.random.default_rng(5).normal(0, 0.5, (H, W, 1))).astype(np.float32)
    r = run([(noisy, c)])
    st = r["measured"]["structure"]
    assert st["detail_ratio"]["max"] > 1.25 and st["correlation"]["min"] < 0.9
    assert check(r, "structure.detail_added")["verdict"] == "REVIEW"
    assert check(r, "structure.correlation")["verdict"] == "REVIEW"


def test_without_a_transfer_the_source_is_not_assumed():
    c = grey_texture(24)
    with pytest.raises(ValueError):
        QaMeter(ENC, source_transfer="gamma24")                     # primaries missing
    with pytest.raises(ValueError):
        QaMeter(ENC, source_transfer="bt1886", source_primaries="rec709")
    r = run([(linear_of(c), c)] * 3, source_transfer=None, source_primaries=None)
    assert check(r, "temporal.source_relative_exposure")["verdict"] == "NOT_MEASURED"
    assert any("does not assume" in x["why"] for x in r["not_measured"])
    st = r["measured"]["structure"]                                   # structure falls back to the luma code,
    assert "luma code" in st["basis"] and st["detail_ratio"]["median"] == pytest.approx(1.0, abs=0.1)  # roughly
