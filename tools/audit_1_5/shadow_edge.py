"""Controlled chroma-edge replay through the same FFmpeg decoder used by G02."""
from pathlib import Path
import sys
import tempfile

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.t3.shadow_input import decoded


def edge(path, chroma):
    # The left half is always reference black. Only the right half changes.
    h, w = 32, 64
    scale = 2 if chroma == "420jpeg" else 1
    ramp = [0, 1, 2, 3, 2, 1, 0]
    with path.open("wb") as f:
        f.write(f"YUV4MPEG2 W{w} H{h} F24:1 Ip A1:1 C{chroma} XCOLORRANGE=LIMITED\n".encode())
        for delta in ramp:
            y = np.full((h, w), 16, np.uint8)
            cb = np.full((h//scale, w//scale), 128, np.uint8)
            cr = cb.copy()
            cb[:, w//(2*scale):] += delta
            f.write(b"FRAME\n")
            for plane in (y, cb, cr):
                f.write(plane.tobytes())
    rgb = decoded(path, (len(ramp), h, w, 3))
    np.testing.assert_array_equal(rgb[0], 0)
    np.testing.assert_array_equal(rgb, rgb[::-1])
    np.testing.assert_array_equal(rgb[:, :, :w//4], 0)
    assert rgb[1, 0, -1, 2] > 0
    left = rgb[:, :, :w//2]
    if scale == 1:
        np.testing.assert_array_equal(left, 0)
    print(chroma, "peak RGB16 on constant black half", left.max(axis=(1, 2, 3)).tolist(),
          "nonzero pixels", (left.max(-1) > 0).sum(axis=(1, 2)).tolist())


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        for fmt in ("444", "420jpeg"):
            edge(Path(tmp)/(fmt+".y4m"), fmt)
