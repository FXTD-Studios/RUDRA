"""G03 native delivery controls, development only. Run with pytest -s for patch measurements."""
import hashlib
import json
import os
from pathlib import Path
import subprocess

import numpy as np
import pytest

from rudra.delivery.profiles import hlg_eotf
from tools.b0.run import pq_to_nits

EXE = os.getenv("RUDRA_NATIVE_QA")
pytestmark = pytest.mark.skipif(not EXE, reason="set RUDRA_NATIVE_QA and provide ffmpeg and ffprobe")
W, H, N = 256, 128, 24
LEVELS = [0.1, 1., 100., 400.]


@pytest.mark.parametrize("flags", [
    ["--hevc-quality", "qp3"],
    ["--hevc-quality", "qp4", "--hevc-quality", "qp4"],
    ["--hevc-quality", "qp4", "--target", "ffv1rgb16"],
    ["--target", "prores422hq", "--hevc-quality", "qp4"],
])
def test_invalid_hevc_options_before_render(tmp_path, flags):
    result = subprocess.run([EXE, "deliver", str(tmp_path), "--output", str(tmp_path/"out"), *flags],
                            capture_output=True, timeout=30)
    assert result.returncode == 64 and b"--hevc-quality" in result.stderr
    assert not list(tmp_path.iterdir())


@pytest.mark.parametrize("target", ["hdr10", "hlg"])
def test_qp4_colour(tmp_path, target):
    folder = tmp_path / "frames"
    folder.mkdir()
    tint = np.array([[1.3, .85, .5], [.6, 1., 1.6]])
    tint /= (tint @ [.2627, .678, .0593])[:, None]
    truth = tint[:, None, :] * np.array([.1, 2., 100., 400.])[None, :, None]
    frame = truth.repeat(64, axis=0).repeat(64, axis=1).astype(np.float32)
    for i in range(8):
        np.save(folder/f"{i}.npy", frame)
    info = json.loads(subprocess.check_output([
        EXE, "deliver", str(folder), "--output", str(tmp_path/target), "--target", target,
        "--source-space", "rec2020", "--nits-scale", "1", "--strict-colour", "--hevc-quality", "qp4",
        "--peak-nits", "1000", "--fps", "24"], timeout=90))
    assert info["hevc_quality"] == "qp4" and info["tags_verified"]
    trc = 16 if target == "hdr10" else 18
    vf = (f"zscale=matrixin=2020_ncl:transferin={trc}:primariesin=2020:rangein=limited:"
          f"matrix=gbr:transfer={trc}:primaries=2020:range=full,format=gbrp16le,format=rgb48le")
    raw = subprocess.check_output(["ffmpeg", "-v", "error", "-i", info["file"], "-vf", vf,
                                   "-fps_mode", "passthrough", "-f", "rawvideo", "-"], timeout=30)
    codes = np.frombuffer(raw, "<u2").reshape(8, H, W, 3)/65535.
    rgb = pq_to_nits(codes) if target == "hdr10" else hlg_eotf(codes, 1000)
    for y, x in np.ndindex(2, 4):
        patch = rgb[:, 64*y+24:64*y+40, 64*x+24:64*x+40]
        assert np.isfinite(patch).all() and patch.min() > 0
        err = np.log2(patch/truth[y, x])
        assert np.percentile(np.abs(err), 95, axis=(0, 1, 2)).max() <= .15
        assert np.percentile(np.abs(np.diff(err, axis=0)), 95, axis=(0, 1, 2)).max() <= .10


@pytest.mark.parametrize("qp4", [False, True])
@pytest.mark.parametrize("target,transfer", [("hdr10", "smpte2084"), ("hlg", "arib-std-b67")])
def test_neutral_delivery(tmp_path, target, transfer, qp4):
    folder = tmp_path / "frames"
    folder.mkdir()
    stops = np.zeros(N)
    stops[8:16] = .25
    truth = np.exp2(stops[:, None]) * LEVELS
    for i, levels in enumerate(truth):
        row = np.repeat(levels, W // len(LEVELS))
        np.save(folder / f"{i:03}.npy", np.broadcast_to(row[None, :, None], (H, W, 3)).astype(np.float32))

    result = subprocess.check_output([EXE, "deliver", str(folder), "--output", str(tmp_path / target),
                                      "--source-space", "rec2020", "--nits-scale", "1", "--peak-nits", "1000",
                                      "--target", target, "--fps", "24", "--qa-report", "on",
                                      *(["--hevc-quality", "qp4"] if qp4 else [])], timeout=90)
    info = json.loads(result)
    assert info.get("hevc_quality") == ("qp4" if qp4 else None)
    movie = Path(info["file"])
    report = json.loads((tmp_path / (target + "_qa.json")).read_bytes())["render"]
    assert report["measurement_stage"] == "linear_pre_encode" and report["frames"] == N
    assert report["sha256"] == hashlib.sha256(movie.read_bytes()).hexdigest()
    stream = json.loads(subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", "v:0",
                         "-show_streams", "-of", "json", str(movie)], timeout=30))["streams"][0]
    for key, value in {"width": W, "height": H, "pix_fmt": "yuv420p10le", "color_range": "tv",
                       "color_space": "bt2020nc", "color_transfer": transfer, "color_primaries": "bt2020",
                       "avg_frame_rate": "24/1"}.items():
        assert stream[key] == value, (key, stream[key])
    raw = subprocess.check_output(["ffmpeg", "-v", "error", "-i", str(movie), "-map", "0:v:0",
                                   "-fps_mode", "passthrough", "-f", "rawvideo", "-"], timeout=30)
    planes = np.frombuffer(raw, "<u2").reshape(N, H*W*3//2)
    # Only a neutral chart permits direct interpretation of Y' as a transfer code.
    assert np.abs(planes[:, H*W:].astype(int) - 512).max() <= 2
    codes = (planes[:, :H*W].reshape(N, H, W).astype(float) - 64) / 876
    if target == "hdr10":
        nits = pq_to_nits(codes)
    else:
        nits = hlg_eotf(np.repeat(codes[..., None], 3, axis=-1), 1000)[..., 1]
    failures = []
    for k, level in enumerate(LEVELS):
        patch = nits[:, 32:96, k*64+16:k*64+48]
        assert np.isfinite(patch).all() and patch.min() > 0
        delta = np.diff(np.log2(patch), axis=0)
        still = np.percentile(np.abs(delta[np.diff(stops) == 0]), 95)
        steps = np.median(delta[[7, 15]], axis=(1, 2))
        error = np.percentile(np.abs(np.log2(patch / truth[:, k, None, None])), 95)
        print(f"{target} {level:g} nits: still {still:.6f}, up {steps[0]:.6f}, down {steps[1]:.6f}, level {error:.6f}")
        if still > .10 or np.max(np.abs(steps - [.25, -.25])) > .10 or error > .15:
            failures.append(level)
    assert not failures, failures
