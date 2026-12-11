"""A1: gen_stream.py writes gen.py's sequences, one frame at a time (same seed, same frames, same decoded pixels)."""
import os, shutil, subprocess, sys
import numpy as np
import pytest

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(HERE, "..", "tools", "dead_pixel_eval")
pytestmark = pytest.mark.skipif(shutil.which("ffmpeg") is None, reason="needs ffmpeg")


def decoded(path):
    return subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"],
                          check=True, capture_output=True).stdout


def test_gen_stream_matches_gen(tmp_path):
    pytest.importorskip("cv2")
    src = tmp_path / "src.mkv"
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=s=1920x1080:r=24", "-frames:v", "3",
                    "-c:v", "ffv1", "-pix_fmt", "gbrp10le", str(src)], check=True)
    for tool, out in (("gen.py", "a"), ("gen_stream.py", "b")):
        subprocess.run([sys.executable, os.path.join(TOOLS, tool), str(src), str(tmp_path / out), "--frames", "3",
                        "--seed", "7", "--faults", "12"], check=True, capture_output=True)
    assert open(tmp_path / "a" / "faults.json").read() == open(tmp_path / "b" / "faults.json").read()
    for k in ("pixel_clean", "pixel_fault", "bayer_clean", "bayer_fault"):
        assert decoded(str(tmp_path / "a" / f"{k}.mkv")) == decoded(str(tmp_path / "b" / f"{k}.mkv")), k


def test_gen_stream_any_size(tmp_path):
    pytest.importorskip("cv2")
    src = tmp_path / "src.mkv"
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=s=640x360:r=24", "-frames:v", "2",
                    "-c:v", "ffv1", "-pix_fmt", "gbrp10le", str(src)], check=True)
    subprocess.run([sys.executable, os.path.join(TOOLS, "gen_stream.py"), str(src), str(tmp_path / "o"), "--frames", "2",
                    "--faults", "6", "--static"], check=True, capture_output=True)
    raw = np.frombuffer(decoded(str(tmp_path / "o" / "bayer_fault.mkv")), np.uint16)
    assert raw.size == 2 * 640 * 360 * 3
    import json
    assert json.load(open(tmp_path / "o" / "meta.json"))["width"] == 640
