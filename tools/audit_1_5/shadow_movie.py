"""Exercise the 8-bit temporal cleanup on a dim-to-black transition."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np


def check(cli, root):
    src = root / "dim.mkv"
    codes = np.zeros((8, 96, 256), np.uint8)
    codes[:, :, 128:] = np.arange(128) // 8
    codes[:4, :, :128] = 1
    codes[6:, :, :128] = 2
    raw = np.full((8, 3, 96, 256), 128, np.uint8)
    raw[:, 0] = codes + 16
    subprocess.run(["ffmpeg", "-v", "error", "-f", "rawvideo", "-s", "256x96", "-r", "24",
                    "-pix_fmt", "yuv444p", "-i", "-", "-c:v", "libx264", "-qp", "0",
                    "-color_range", "tv", "-colorspace", "bt709", "-color_primaries", "bt709",
                    "-color_trc", "bt709", src], input=raw.tobytes(), check=True)
    for mode in ("default", "protected"):
        path = root / (mode + ".mkv")
        grade = root / (mode + ".json")
        opts = dict(analytic=True, source_curve="bt1886_shoulder")
        if mode == "protected":
            opts["protect_black"] = True
        grade.write_text(json.dumps(opts))
        subprocess.run([cli, "video", "-", src, "--input-transfer", "rec709", "--input-primaries",
                        "rec709", "--input-matrix", "bt709", "--input-range", "limited", "--grade",
                        grade, "--output", path, "--audio", "none", "--format", "ffv1rgb16",
                        "--static-hold", "off"], check=True, stdout=subprocess.DEVNULL)
        report = json.loads(Path(str(path) + ".json").read_text())
        if report.get("protect_black", False) != (mode == "protected"):
            raise ValueError("Incorrect black protection report")
        data = subprocess.check_output(["ffmpeg", "-v", "error", "-i", path, "-pix_fmt", "rgb48le",
                                        "-f", "rawvideo", "-"])
        rgb = np.frombuffer(data, "<u2").reshape(8, 96, 256, 3)
        print(mode, rgb[:, 48, 32, 0].tolist())
        if mode == "default":
            baseline = rgb
        else:
            np.testing.assert_array_equal(rgb[codes == 0], 0)
            np.testing.assert_array_equal(rgb[codes > 0], baseline[codes > 0])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    with tempfile.TemporaryDirectory() as tmp:
        check(parser.parse_args().cli, Path(tmp))
