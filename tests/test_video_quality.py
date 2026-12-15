"""G03 opt-in video regression checks. Synthetic SDR only."""
import json
import os
from pathlib import Path
import subprocess

import numpy as np
import pytest

from tools.g13.paired_delivery import TRANSFERS, compare, d, decode, stable_neighbours, subset
from tools.g13.video_capture import video_args

EXE = os.getenv("RUDRA_NATIVE_QA")
pytestmark = pytest.mark.skipif(not EXE, reason="requires native video, ffmpeg and ffprobe")


@pytest.mark.parametrize("flags", [
    ["--hevc-quality", "qp4"],
    ["--hevc-quality", "qp1", "--hevc-quality", "qp1"],
    ["--hevc-quality", "qp1", "--format", "ffv1rgb16"],
    ["--format", "prores422", "--hevc-quality", "qp1"],
    ["--crf", "12", "--hevc-quality", "qp1"],
    ["--hevc-quality", "qp1", "--preset", "slow"],
])
def test_reject_before_render(tmp_path, flags):
    result = subprocess.run([EXE, "video", "-", "missing.mkv", "--output", str(tmp_path/"reject.mp4"),
                             *flags], capture_output=True, timeout=30)
    assert result.returncode == 64 and b"--hevc-quality" in result.stderr
    assert not list(tmp_path.iterdir())


def test_extended_video(tmp_path, monkeypatch):
    monkeypatch.setattr(d, "FF", "ffmpeg")
    shape = n, h, w = (96, 216, 384)
    src = tmp_path/"moving.mkv"
    y = np.broadcast_to(np.linspace(26, 72, w).astype(np.uint8), shape).copy()
    for i in range(n):
        x = (i*5) % (w-32)
        y[i, 24:88, x:x+32] = 220
    planes = np.full((n, h*3//2, w), 128, np.uint8)
    planes[:, :h] = y
    d.ff(["-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-r", "24", "-i", "-",
          "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=4",
          "-c:v", "ffv1", "-c:a", "pcm_s16le", "-color_range", "tv", "-colorspace", "bt709",
          "-color_primaries", "bt709", "-color_trc", "bt709", str(src)], planes.tobytes())
    master = tmp_path/"master.mkv"
    subprocess.run(video_args(EXE, src, master, "ffv1rgb16", tmp_path), check=True, timeout=180)
    data = d.ff(["-i", str(master), "-map", "0:v:0", "-fps_mode", "passthrough",
                 "-pix_fmt", "rgb48le", "-f", "rawvideo", "-"], b"")
    lut = d.pq_to_nits(np.arange(65536)/65535.)
    rgb = lut[np.frombuffer(data, "<u2").reshape(*shape, 3)]
    ref = rgb @ d.W
    mask = stable_neighbours(rgb, ref)
    del rgb, data
    failures = []
    for target in TRANSFERS:
        for arm in ("shipped", "qp1"):
            dst = tmp_path/f"{target}_{arm}.mp4"
            args = video_args(EXE, src, dst, target, tmp_path)
            args[args.index("--audio")+1] = "aac"
            args[args.index("--dynamic-metadata")+1] = "on"
            if arm == "qp1":
                args += ["--hevc-quality", arm]
            subprocess.run(args, check=True, timeout=180)
            meta = json.loads(Path(str(dst)+".json").read_bytes())
            assert meta["qc"]["passed"] and meta["qc"]["video_frames"] == n
            assert meta.get("hevc_quality", "shipped") == arm
            audio = json.loads(subprocess.check_output([
                "ffprobe", "-v", "error", "-select_streams", "a", "-show_streams", "-of", "json", str(dst)
            ], timeout=30))["streams"]
            assert len(audio) == 1 and audio[0]["codec_name"] == "aac"
            assert int(audio[0]["sample_rate"]) == 48000 and audio[0]["channels"] == 1
            assert abs(float(audio[0]["duration"])-4) <= 1/24
            embedded = False
            if target == "hdr10":
                dynamic = meta["hdr_metadata"]["hdr10plus"]
                assert json.loads((tmp_path/dynamic["file"]).read_bytes())
                embedded = dynamic["embedded"]
                if embedded:
                    assert meta["qc"]["hdr10plus"]["passed"]
            output = decode(dst, target, shape)
            score = compare(ref, output)
            extra = subset(mask, output)
            print("G03", json.dumps(dict(target=target, arm=arm, size=dst.stat().st_size,
                                         embedded=embedded, **score, neighbourhood=extra)))
            if arm == "qp1" and (score["result"] != "PASS" or extra["result"] != "PASS"):
                failures.append((target, score, extra))
    assert not failures, failures
