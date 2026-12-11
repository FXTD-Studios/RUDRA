"""1.5 Step 6 (29 Nov 2026): horizontal stripes inside the fill, measured on every fill for the QC report.

1.3.1's test of 8 fill steps instead of 30 passed every shot gate on 09V, yet its pictures showed horizontal stripes
over the sky (caught by eye; release notes 1.3.1, Known limits). The stripes are bands about 36 rows apart (twice
that rate too) on the full-size frame: on 09V their row profile put 51-65 % of its energy at periods of 4-20 rows,
against 27-31 % with 30 steps.

The measure, per sampled frame, over the fill (rudra.generated > 0.5, eroded 4 px): the high-pass of log2
luminance (minus its Gaussian blur, sigma 3 px) averaged along each row and along each column (rows and columns
with at least 32 fill pixels). Texture averages out along a line in both directions alike; a stripe survives the
average along its row only. The stripe level is sqrt(max(0, std(rows)^2 - std(columns)^2)), in stops.
"""
from __future__ import annotations

import numpy as np

STRIPE_LUMA = np.array([0.2722287168, 0.6740817658, 0.0536895174], np.float32)   # AP1, as the shot gates
STRIPE_LIMIT_STOPS = 0.03     # 09V: 8 steps 0.039..0.080, 30 steps 0.013..0.022 (tools/stripe_study.py)
STRIPE_EVERY = 8              # one frame in 8 is measured (and the last)
STRIPE_SIGMA = 3.0
STRIPE_MIN_LINE = 32
STRIPE_MIN_PIXELS = 2000


def stripe_level(rgb: np.ndarray, alpha: np.ndarray) -> float | None:
    """The stripe level of one frame's fill, in stops; None when the fill is too small to tell."""
    import cv2
    m = cv2.erode((np.asarray(alpha) > 0.5).astype(np.uint8), np.ones((9, 9), np.uint8)) > 0
    if int(m.sum()) < STRIPE_MIN_PIXELS:
        return None
    lum = np.log2(np.maximum(np.asarray(rgb, np.float32) @ STRIPE_LUMA, 1e-6)).astype(np.float32)
    hp = np.where(m, lum - cv2.GaussianBlur(lum, (0, 0), STRIPE_SIGMA), 0.0)
    rc, cc = m.sum(1), m.sum(0)
    rows = hp.sum(1)[rc >= STRIPE_MIN_LINE] / rc[rc >= STRIPE_MIN_LINE]
    cols = hp.sum(0)[cc >= STRIPE_MIN_LINE] / cc[cc >= STRIPE_MIN_LINE]
    if rows.size < 8 or cols.size < 8:
        return None
    return float(np.sqrt(max(0.0, float(np.var(rows)) - float(np.var(cols)))))


class StripeMeter:
    """Frame by frame (every STRIPE_EVERY-th and the last): add(index, rgb, alpha, last=False); report()."""

    def __init__(self, every: int = STRIPE_EVERY):
        self.every = max(1, int(every))
        self.levels: list[tuple[int, float]] = []

    def add(self, index: int, rgb: np.ndarray, alpha: np.ndarray, last: bool = False) -> None:
        if index % self.every and not last:
            return
        level = stripe_level(rgb, alpha)
        if level is not None:
            self.levels.append((int(index), level))

    def report(self) -> dict:
        if not self.levels:
            return {'fill_stripes_max_stops': None, 'fill_stripes_median_stops': None, 'fill_stripes_frames': 0,
                    'fill_stripes_limit_stops': STRIPE_LIMIT_STOPS, 'fill_stripes_pass': None, 'fill_stripes_worst_frame': None}
        v = np.array([l for _, l in self.levels])
        worst = self.levels[int(np.argmax(v))][0]
        top = round(float(v.max()), 4)   # PR #109 review: the pass decision on the value written, as the QC report reads it
        return {'fill_stripes_max_stops': top, 'fill_stripes_median_stops': round(float(np.median(v)), 4),
                'fill_stripes_frames': len(self.levels), 'fill_stripes_limit_stops': STRIPE_LIMIT_STOPS,
                'fill_stripes_pass': bool(top <= STRIPE_LIMIT_STOPS), 'fill_stripes_worst_frame': worst}
