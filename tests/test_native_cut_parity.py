"""G09. Compare whole shot ranges on identical inputs, including the initial shot."""
import json
import os
import subprocess

import numpy as np
import pytest

from rudra.qa import input_analysis

CLI = os.getenv("RUDRA_NATIVE_QA")
pytestmark = pytest.mark.skipif(not CLI, reason="provide the built native CLI and ffmpeg")


@pytest.mark.parametrize("levels,starts", [
    ([96]*5 + [200]*4 + [24]*3, [0, 5, 9]),
    ([96]*8 + [200]*4 + [24]*3, [0, 8, 12]),
    (list(range(32, 221, 4)), [0]),
    ([32]*7 + [220] + [32]*6, [0, 7, 8]),
], ids=["conform", "offset", "fade", "flash"])
def test_native_and_a1_cuts(tmp_path, levels, starts):
    clip, out = tmp_path / "plate.mp4", tmp_path / "shots.json"
    pixels = np.broadcast_to(np.uint8(levels)[:, None, None, None], (len(levels), 36, 64, 3))
    subprocess.run(["ffmpeg", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "64x36",
                    "-r", "24", "-i", "-", "-vf", "format=yuv420p,setparams=color_primaries=bt709:"
                    "color_trc=bt709:colorspace=bt709:range=tv", "-c:v", "libx264", "-preset", "ultrafast",
                    "-crf", "1", "-color_range", "tv",
                    "-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", str(clip)],
                   input=pixels.tobytes(), check=True, timeout=30)
    assert input_analysis.main([str(clip)]) == 0
    a1 = json.loads((tmp_path / "plate_input_analysis.json").read_bytes())
    assert not a1["source"]["colour"]["unknown"] and not a1["assumptions"]
    assert a1["source"]["frames"] == len(levels)
    subprocess.run([CLI, "conform", str(clip), "--detect", "--output", str(out)], check=True, timeout=30)
    shots = json.loads(out.read_bytes())["shots"]
    assert [s["first"] for s in shots] == a1["measured"]["cuts"]["frames"] == starts
    assert [s["last"] for s in shots] == [n-1 for n in starts[1:] + [len(levels)]]
