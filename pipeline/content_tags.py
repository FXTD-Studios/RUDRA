"""1.5 Step 8: what a training pair shows, by cheap rules on its SDR frame.

The data report (pipeline/data_report.py) has to say how much of a corpus is
skies, lamps, windows, faces and night, the content RUDRA is judged on. No
model labels these here: each tag is a rule on the 8-bit SDR, measured at
256 pixels wide, and the report calls them heuristic. Spot-check a sample
(--sheet in data_report.py) before trusting a share.

  night    (reported as "night / low-key") a low-key frame (night, or a dark interior or forest): median luma
           code under 55 and its brightest 5 % under 200
  sky      the top third holds a smooth, bright area: at least 30 % of its
           pixels above code 150 with little texture, blue-ish or clipped white,
           and that area is brighter than the bottom third by 25 codes (so a
           white wall or snow alone is not a sky)
  lamps    small separate bright sources: 1 to 40 areas of the fill's clip
           mask (max(R, G, B) >= 250) each 0.005 % to 0.5 % of the frame and
           compact, whose surroundings (a 4-pixel ring) are under code 140, in a
           frame whose median is under 110 (sun glints in daylight are not lamps)
  windows  a large bright opening: an area of that mask of at least 0.5 % of
           the frame that fills at least 55 % of its bounding box, touches
           neither side nor the top, and is framed darker (its ring 60 codes
           under it): a window, a door, a screen, not an overexposed sky
  faces    OpenCV's frontal-face Haar cascade (when the OpenCV build has it;
           otherwise not measured, and the report says so)
"""
from __future__ import annotations

import os
from functools import lru_cache
from pathlib import Path

import numpy as np

TAGS = ("night", "sky", "lamps", "windows", "faces")
TAGS_VERSION = "content_tags:v3"
WIDTH = 256


def _luma(rgb8: np.ndarray) -> np.ndarray:
    return rgb8[..., 0] * 0.2126 + rgb8[..., 1] * 0.7152 + rgb8[..., 2] * 0.0722


def _components(mask: np.ndarray, y: np.ndarray, min_area: float):
    """(area, x, y, w, h, ring luma) of each area of `mask` of at least min_area pixels."""
    import cv2
    n, labels, stats, _ = cv2.connectedComponentsWithStats(mask.astype(np.uint8), connectivity=4)
    out = []
    kernel = np.ones((9, 9), np.uint8)
    for i in range(1, n):
        x0, y0, w, h, a = (int(v) for v in stats[i])
        if a < min_area:
            continue
        pad = 5
        ys, xs = slice(max(0, y0 - pad), y0 + h + pad), slice(max(0, x0 - pad), x0 + w + pad)
        m = (labels[ys, xs] == i).astype(np.uint8)
        ring = (cv2.dilate(m, kernel) > 0) & (m == 0)
        rl = float(y[ys, xs][ring].mean()) if ring.any() else 255.0
        out.append((a, x0, y0, w, h, rl))
    return out


@lru_cache(maxsize=1)
def _face_cascade():
    import cv2
    base = os.environ.get("RUDRA_HAAR_DIR") or getattr(getattr(cv2, "data", None), "haarcascades", "") or ""
    path = Path(base) / "haarcascade_frontalface_default.xml"
    if not path.is_file() or not hasattr(cv2, "CascadeClassifier"):
        return None
    c = cv2.CascadeClassifier(str(path))
    return None if c.empty() else c


def faces_measurable() -> bool:
    return _face_cascade() is not None


def small(rgb8: np.ndarray) -> np.ndarray:
    import cv2
    h, w = rgb8.shape[:2]
    if w <= WIDTH:
        return rgb8
    return cv2.resize(rgb8, (WIDTH, max(1, int(round(h * WIDTH / w)))), interpolation=cv2.INTER_AREA)


def tag_frame(rgb8: np.ndarray) -> dict:
    """{tag: bool or None (not measured)} for one 8-bit RGB frame, plus the numbers behind them."""
    import cv2
    img = small(np.asarray(rgb8, np.uint8))
    h, w = img.shape[:2]
    n = float(h * w)
    y = _luma(img.astype(np.float32))
    median, p95 = float(np.median(y)), float(np.percentile(y, 95))
    night = median < 55.0 and p95 < 200.0
    top = img[: max(1, h // 3)].astype(np.float32)
    ty = _luma(top)
    texture = np.abs(cv2.Laplacian(ty, cv2.CV_32F, ksize=3))
    bright = ty > 150.0
    smooth = texture < 12.0
    blueish = top[..., 2] >= top[..., 0] - 4.0
    sky_px = bright & smooth & (blueish | (top.min(axis=-1) > 235.0))
    sky_share = float(sky_px.mean())
    bottom = float(np.mean(y[2 * h // 3:])) if h >= 3 else 255.0
    sky = sky_share >= 0.30 and float(ty[sky_px].mean()) >= bottom + 25.0
    clip = img.max(axis=-1) >= 250
    comps = _components(clip, y, 0.00005 * n)
    lamp_n = sum(1 for a, _, _, bw, bh, ring in comps
                 if a <= 0.005 * n and a >= 0.4 * bw * bh and ring < 140.0)
    lamps = 1 <= lamp_n <= 40 and median < 110.0   # a lit source shows as one in a dim scene, not in daylight
    windows = any(a >= 0.005 * n and a >= 0.55 * bw * bh and x0 > 0 and y0 > 0 and x0 + bw < w
                  and ring < 190.0   # framed darker: 60 codes under the clipped opening
                  for a, x0, y0, bw, bh, ring in comps)
    faces = None
    if (c := _face_cascade()) is not None:
        grey = cv2.cvtColor(img, cv2.COLOR_RGB2GRAY)
        faces = len(c.detectMultiScale(grey, scaleFactor=1.1, minNeighbors=5, minSize=(16, 16))) > 0
    return {"night": night, "sky": sky, "lamps": lamps, "windows": windows, "faces": faces,
            "median_code": round(median, 1), "p95_code": round(p95, 1), "sky_share": round(sky_share, 3),
            "lamp_areas": lamp_n, "clip_share": round(float(clip.mean()), 5)}


def tag_file(path: str | Path) -> dict:
    import cv2
    img = cv2.imread(str(path), cv2.IMREAD_COLOR)
    if img is None:
        raise FileNotFoundError(str(path))
    if img.dtype != np.uint8:
        img = (img / 257).astype(np.uint8)
    return tag_frame(img[..., ::-1])
