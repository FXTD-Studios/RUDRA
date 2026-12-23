"""The input analysis reference (2.0 milestone A1) on synthetic frames with a known answer. These test that the
analysis measures correctly; they are not evidence about any real footage."""
import json
import shutil
import subprocess

import numpy as np
import pytest

cv2 = pytest.importorskip("cv2")

from rudra.qa import input_analysis as ia  # noqa: E402

H, W = 270, 480
TAGGED = {"color_transfer": "bt709", "color_primaries": "bt709", "color_space": "bt709", "color_range": "tv",
          "pix_fmt": "yuv420p", "width": 1920, "height": 1080}


def smooth(seed: int, h: int = H, w: int = W) -> np.ndarray:
    """A smooth picture of luma 30..230, as levels in a real frame are."""
    base = cv2.GaussianBlur(np.random.default_rng(seed).normal(0, 1, (h, w)).astype(np.float32), (0, 0), 6)
    return (base - base.min()) / (base.max() - base.min()) * 200 + 30


def textured(seed: int, h: int = H, w: int = W) -> np.ndarray:
    """Smooth levels with fine texture on top, as a real background has (phase correlation follows texture)."""
    fine = cv2.GaussianBlur(np.random.default_rng(seed + 100).normal(0, 1, (h, w)).astype(np.float32), (0, 0), 1.5)
    return np.clip(smooth(seed, h, w) * 0.8 + 20 + fine / fine.std() * 12, 5, 250)


def rgb_of(luma: np.ndarray, noise: float = 0.0, seed: int = 0) -> np.ndarray:
    """Grey frames: the same value, and the same grain, in each channel."""
    y = luma + (np.random.default_rng(seed).normal(0, noise, luma.shape) if noise else 0)
    return np.repeat(np.clip(np.round(y), 0, 255).astype(np.uint8)[..., None], 3, axis=2)


def analyzer(identity=None, samples=None):
    return ia.InputAnalyzer(identity or ia.colour_identity(TAGGED), samples)


def test_the_colour_identity_says_how_each_part_is_known():
    c = ia.colour_identity(TAGGED)
    assert (c["transfer"]["value"], c["transfer"]["how_known"]) == ("rec709", "tagged")
    assert (c["primaries"]["value"], c["matrix"]["value"], c["range"]["value"]) == ("rec709", "bt709", "limited")
    assert c["unknown"] == [] and c["bit_depth"] == 8 and c["hdr_source"] is False
    u = ia.colour_identity({"pix_fmt": "yuv420p10le", "width": 1920, "height": 1080})
    assert u["unknown"] == ["transfer", "primaries", "matrix", "range"] and u["bit_depth"] == 10
    assert u["transfer"]["value"] is None and u["transfer"]["app_1_5_assumes"] == "rec709"   # named, not taken
    assert u["matrix"]["app_1_5_assumes"] == "bt709"
    given = ia.colour_identity({"pix_fmt": "rgb24"}, transfer="gamma24", primaries="rec709")
    assert given["transfer"]["how_known"] == "user" and given["unknown"] == []
    assert ia.colour_identity({"color_transfer": "smpte2084"})["hdr_source"] is True
    with pytest.raises(ValueError):
        ia.colour_identity({}, transfer="bt1886")


@pytest.mark.parametrize("sigma", [2.0, 4.0])
def test_noise_is_measured_in_each_band(sigma):
    ramp = np.tile(np.linspace(20, 240, W, dtype=np.float32), (H, 1))      # every band, no texture
    y = ia.luma_codes(rgb_of(ramp, sigma, seed=1))
    expected = (sigma ** 2 + 1 / 12) ** 0.5                                 # the grain and the 8-bit rounding
    for band, rng in ia.NOISE_BANDS.items():
        est = ia.noise_sigma(y, rng)
        assert est == pytest.approx(expected, rel=0.10), band


def test_a_cut_is_found_once_and_grain_is_not_a_cut():
    a, b = analyzer(), smooth(2)
    first = smooth(1)
    for i in range(5):
        a.add(rgb_of(first, 1.0, seed=i))
    for i in range(5):
        a.add(rgb_of(b * 0.4, 1.0, seed=10 + i))   # another scene: other shapes, and darker
    r = a.report()
    assert r["measured"]["cuts"]["frames"] == [0, 5] and r["measured"]["cuts"]["note"] is None


def test_a_pan_is_global_motion_and_a_mover_is_local():
    big = textured(3, H + 40, W + 60)
    pan = analyzer()
    for i in range(6):
        pan.add(rgb_of(big[10:10 + H, 3 * i:3 * i + W]))
    m = pan.report()["measured"]["motion"]
    assert m["global_speed_px_p50"] == pytest.approx(3.0, abs=0.3)
    assert m["local_share_p95"] < 0.05

    still = analyzer()
    frame = rgb_of(smooth(4))
    for _ in range(4):
        still.add(frame)
    m = still.report()["measured"]["motion"]
    assert m["global_speed_px_p95"] < 0.1 and m["static_share_p50"] == 1.0 and m["local_share_p95"] == 0.0

    mover = analyzer()
    bg, patch = textured(5), textured(6, 60, 60)
    for i in range(6):
        y = bg.copy()
        y[100:160, 100 + 5 * i:160 + 5 * i] = patch
        mover.add(rgb_of(y))
    m = mover.report()["measured"]["motion"]
    assert m["global_speed_px_p95"] < 1.0
    assert 0.01 < m["local_share_p50"] < 0.06


def test_clipping_and_what_will_be_inferred():
    y = smooth(7) * 0.9
    y[50:90, 200:240] = 255                     # a blown window, 1,600 pixels
    y[200, 50] = 255                            # a speck, under the smallest area that counts
    a = analyzer()
    a.add(rgb_of(y))
    r = a.report()
    n = H * W
    f = r["frames"][0]
    assert f["full_white_share"] == pytest.approx(1601 / n, rel=1e-4)
    assert f["fully_clipped_core_share"] == pytest.approx(1600 / n, rel=1e-4)
    assert f["largest_clipped_area_share"] == pytest.approx(1600 / n, rel=1e-4)
    assert r["to_be_inferred"]["fully_clipped_core_share_max"] == pytest.approx(1600 / n, rel=1e-4)
    assert "not recover" in r["to_be_inferred"]["note"] or "not recovered" in json.dumps(r)


def test_a_folder_of_frames_reports_its_unknown_colour(tmp_path):
    for i in range(4):
        cv2.imwrite(str(tmp_path / f"f_{i:04d}.png"), rgb_of(smooth(8), 1.0, seed=i))
    out = tmp_path / "out"
    assert ia.main([str(tmp_path), "--out", str(out)]) == 0
    r = json.loads((out / "input_analysis.json").read_text(encoding="utf-8"))
    assert r["schema"] == "rudra.input_analysis" and r["source"]["frames"] == 4
    assert r["source"]["colour"]["unknown"] == ["transfer", "primaries"]
    assert {x["what"] for x in r["assumptions"]} == {"transfer", "primaries"}
    assert r["measured"]["cuts"]["note"]                       # the cut detector says what it took
    assert (out / "input_analysis.md").read_text(encoding="utf-8").startswith("# Input analysis")
    assert ia.main([str(tmp_path), "--out", str(out)]) == 2    # never overwritten


@pytest.mark.skipif(shutil.which("ffmpeg") is None, reason="needs ffmpeg")
def test_a_tagged_movie_is_read_as_the_app_reads_it(tmp_path):
    movie = tmp_path / "shot.mkv"
    frames = b"".join(rgb_of(smooth(9), 1.0, seed=i).tobytes() for i in range(6))
    r = subprocess.run(["ffmpeg", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}", "-r", "25",
                        "-i", "-", "-c:v", "ffv1", "-pix_fmt", "yuv444p", "-color_primaries", "bt709", "-color_trc",
                        "bt709", "-colorspace", "bt709", "-color_range", "tv", str(movie)], input=frames)
    if r.returncode != 0:
        pytest.skip("this ffmpeg cannot write FFV1")
    # 12 Dec 2026: a 2025 git build of ffmpeg (first on PATH on the Windows PC) wrote neither the transfer nor the
    # primaries tag asked for here, as it wrote 8 bits when asked for 10; the case is a tagged movie, so skip without one.
    tags = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                           "stream=color_transfer,color_primaries", "-of", "csv=p=0", str(movie)],
                          capture_output=True, text=True).stdout.strip()
    if tags.count("bt709") < 2:
        pytest.skip(f"this ffmpeg did not write the colour tags asked for (ffprobe reads {tags!r})")
    out = tmp_path / "out"
    assert ia.main([str(movie), "--out", str(out)]) == 0
    rep = json.loads((out / "shot_input_analysis.json").read_text(encoding="utf-8"))
    assert rep["source"]["frames"] == 6 and rep["source"]["fps"] == 25
    assert rep["source"]["colour"]["unknown"] == [] and rep["assumptions"] == []
    assert rep["measured"]["cuts"]["frames"] == [0]
