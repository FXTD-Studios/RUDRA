"""1.5 Step 6 (28 Nov 2026): the fill's blend weight settled where the source holds still.

On 04 (welder, analytic route, 1.3.1) the fill failed gate T: 0.226 stop p95 of frame-to-frame change on pixels the
source clips and holds still, against 0.10. tools/settle_fill_study.py found the cause: 88 % of the worst changes sit
where rudra.generated is between 0 and 1 (the feathered edge of the fill, which is most of a small lamp), and they
follow how much that weight moves between frames (p95 change 0.04 stop for a weight step under 0.01, 0.27 for
0.05..0.15). The fill's own level barely pumps (its median gain over the master drifts 0.8..1.06 stop over ~10
frames). The one-frame spike fallback cannot see this: it is not a jump in and out of one frame.

AlphaSettle keeps, per pixel, an exponential average of the blend weight over the frames in which the source pixel
holds still (every code within SETTLE_STILL_CODES of the frame before), restarting wherever it moves, and re-blends
the fill with that weight. Only pixels this frame already fills change (gate O holds), the fill's own colour and
level are kept (only the weight is averaged), and a pixel the source moves is written as made.

On 04's cached fill (85,834 clipped pixels, 97 frames): T p95 0.225 -> 0.138 (beta 0.5), 0.097 (0.25),
0.076 (0.15); median level change 0.0 stop. reports/settle_fill_04_analytic.md.
"""
from __future__ import annotations

import numpy as np

SETTLE_STILL_CODES = 2      # as gate T and FlickerMeter: the source holds still within 2 codes
SETTLE_BETA = 0.25          # the share of this frame's weight in the average (1 = no settling)
PURE_FROM_ALPHA = 0.02      # below this weight the fill's own value cannot be recovered from the blend


def _codes255(codes: np.ndarray) -> np.ndarray:
    c = np.asarray(codes)
    if c.dtype.kind == 'f':
        c = np.rint(np.clip(c, 0.0, 1.0) * 255.0) if c.size and float(np.nanmax(c)) <= 1.0 else np.rint(c)
    return c.astype(np.int16)


class AlphaSettle:
    """Frame by frame, in order: apply(codes, master, out, alpha) -> (out, alpha).

    codes: the source's codes (H, W, 3), uint8 or [0, 1]; master: the master's frame (H, W, 3), linear;
    out: the frame as filled, = (1 - alpha) master + alpha fill; alpha: rudra.generated (H, W)."""

    def __init__(self, beta: float = SETTLE_BETA, still_codes: int = SETTLE_STILL_CODES):
        if not 0.0 < beta <= 1.0:
            raise ValueError('beta must be in (0, 1]')
        self.beta, self.still_codes = float(beta), int(still_codes)
        self.prev: np.ndarray | None = None
        self.avg: np.ndarray | None = None
        self.settled_pixels = 0

    def apply(self, codes, master: np.ndarray, out: np.ndarray, alpha: np.ndarray, view=None):
        """view: the master's SDR view (composite.r_safe_blend's). Given, the settled weight is held to the R
        contract again (PR #109 review): an averaged weight can be larger than the one r_safe_blend accepted for
        this frame, so it is brought down, pixel by pixel, until no 8-bit code of the SDR view changes."""
        a = np.asarray(alpha, np.float32)
        if codes is None:                                    # nothing to tell stillness by: restart
            self.prev, self.avg = None, None
            return out, alpha
        c = _codes255(codes)
        if self.prev is None or self.prev.shape != c.shape or self.avg is None or self.avg.shape != a.shape:
            self.prev, self.avg = c, a.copy()
            return out, alpha
        still = np.abs(c - self.prev).max(-1) <= self.still_codes
        avg = np.where(still, self.avg + self.beta * (a - self.avg), a).astype(np.float32)
        self.prev, self.avg = c, avg
        # Only pixels whose fill can be recovered from the blend are settled; below PURE_FROM_ALPHA a pixel is
        # written as made (PR #109 review: it used to fall back to the master and lose its fill).
        ok = still & (a > PURE_FROM_ALPHA) & (avg > 0)
        if not ok.any() or self.beta >= 1.0:
            return out, alpha
        m, o, w, s = master[ok].astype(np.float32), out[ok].astype(np.float32), a[ok][:, None], avg[ok][:, None]
        pure = (o - (1.0 - w) * m) / w
        new_out, new_alpha = np.array(out, copy=True), np.array(alpha, copy=True)
        if view is not None:
            from .composite import r_safe_blend
            safe_out, safe_alpha = r_safe_blend(m[:, None, :], pure[:, None, :], s[:, 0][:, None], view)
            new_out[ok] = safe_out[:, 0, :].astype(new_out.dtype)
            new_alpha[ok] = safe_alpha[:, 0].astype(new_alpha.dtype)
        else:
            new_out[ok] = ((1.0 - s) * m + s * pure).astype(new_out.dtype)
            new_alpha[ok] = avg[ok].astype(new_alpha.dtype)
        self.settled_pixels += int(ok.sum())
        return new_out, new_alpha
