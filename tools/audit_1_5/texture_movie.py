"""Verify line protection through the 8-bit movie decoder and PQ FFV1 encoder."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np


def check(cli, root):
    src = root / "input.mkv"
    raw = np.full((8, 3, 128, 512), 128, np.uint8)
    x = np.arange(512)
    for i in range(8):
        raw[i, 0, :64] = 96 + ((x + i) // 2) % 2
        raw[i, 0, 64:] = 80 + x // 16
    subprocess.run(["ffmpeg", "-v", "error", "-f", "rawvideo", "-s", "512x128", "-r", "24",
                    "-pix_fmt", "yuv444p", "-i", "-", "-c:v", "ffv1", "-color_range", "tv",
                    "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", src],
                   input=raw.tobytes(), check=True)
    for mode in ("default", "off", "lines"):
        path = root / (mode + ".mkv")
        grade = root / (mode + ".json")
        opts = dict(analytic=True, source_curve="bt1886_shoulder", clean_skies=mode != "off",
                    protect_texture=mode == "lines")
        grade.write_text(json.dumps(opts))
        subprocess.run([cli, "video", "-", src, "--input-transfer", "rec709", "--input-primaries",
                        "rec709", "--input-matrix", "bt709", "--input-range", "limited", "--grade",
                        grade, "--output", path, "--audio", "none", "--format", "ffv1rgb16",
                        "--static-hold", "off"], check=True, stdout=subprocess.DEVNULL)
        report = json.loads(Path(str(path) + ".json").read_text())
        if report.get("protect_texture", False) != (mode == "lines"):
            raise ValueError("Incorrect texture option in movie report")
        data = subprocess.check_output(["ffmpeg", "-v", "error", "-i", path, "-pix_fmt", "rgb48le",
                                        "-f", "rawvideo", "-"])
        rgb = np.frombuffer(data, "<u2").reshape(8, 128, 512, 3)
        stripes = rgb[:, 32, 16:-16, 0]
        ramp = rgb[:, 96, 16:-16, 0]
        high = raw[:, 0, 32, 16:-16] == 97
        contrast = (stripes[high].reshape(8, -1).mean(1) - stripes[~high].reshape(8, -1).mean(1))
        print(mode, "PQ code contrast", contrast.tolist())
        if mode == "default":
            baseline = ramp
        elif mode == "off":
            untouched = stripes
        else:
            np.testing.assert_array_equal(ramp, baseline)
            np.testing.assert_array_equal(stripes, untouched)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    with tempfile.TemporaryDirectory() as tmp:
        check(parser.parse_args().cli, Path(tmp))
