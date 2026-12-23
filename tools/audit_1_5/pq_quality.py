"""Measure limited-range BT.2020 PQ 4:4:4 movie errors against RUDRA's 16-bit RGB TIFFs."""
from pathlib import Path
import subprocess
import sys

import cv2
import numpy as np


def measure(root):
    root = Path(root)
    frames = sorted((root / "pq-export").rglob("pqtest.*.tif"))
    rgb = np.stack([cv2.imread(str(p), cv2.IMREAD_UNCHANGED) for p in frames])
    assert rgb.dtype == np.uint16 and rgb.shape == (6, 288, 512, 3)
    b, g, r = np.moveaxis(rgb.astype(float) / 65535, -1, 0)
    y = 0.2627 * r + 0.6780 * g + 0.0593 * b
    ref = np.rint(np.stack([256 + 3504 * y, 2048 + 1792 * (b - y) / 0.9407,
                            2048 + 1792 * (r - y) / 0.7373], axis=1))
    for folder, ext in [("pq-export", "mov"), ("pq-dnx", "mxf")]:
        movie, = (root / folder).rglob(f"pqtest.{ext}")
        info = subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", "v:0",
                                        "-show_entries", "stream=profile,pix_fmt,color_space,color_transfer,color_primaries,color_range",
                                        "-of", "csv=p=0", str(movie)], text=True)
        print(info.strip())
        raw = subprocess.check_output(["ffmpeg", "-v", "error", "-i", str(movie), "-map", "0:v:0",
                                       "-pix_fmt", "yuv444p12le", "-f", "rawvideo", "-"])
        delta = np.frombuffer(raw, dtype="<u2").reshape(ref.shape) - ref
        for channel, d in zip(("Y", "Cb", "Cr"), delta.transpose(1, 0, 2, 3)):
            a = np.abs(d)
            print(f"{channel} bias={d.mean():.3f} MAE={a.mean():.3f} p99={np.percentile(a, 99):.1f} max={a.max():.0f}")


if __name__ == "__main__":
    measure(sys.argv[1])
