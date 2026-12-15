"""Supplementary development metrics. Inputs are display-linear Rec.2020 RGB nits, THWC."""
from __future__ import annotations

import numpy as np

from rudra.delivery.bench import pu21_encode

W = np.array([.2627, .678, .0593])
PEAK = float(pu21_encode(np.array(10000.0)))


def pu_report(y, truth):
    scores = {}
    for ev in (-3, 0, 3):
        p, t = y * 2.**ev, truth * 2.**ev
        mse = np.mean((pu21_encode(p) - pu21_encode(t))**2)
        scores[str(ev)] = {
            "db": float(10 * np.log10(PEAK**2 / mse)) if mse > 0 else None,
            "exact_pu_match": bool(mse == 0),
            "floor_fraction_out_ref": [float(np.mean(v < .005)) for v in (p, t)],
            "ceiling_fraction_out_ref": [float(np.mean(v > 10000)) for v in (p, t)]}
    return scores


def validate(output, target, codes):
    if (output.ndim != 4 or output.shape[-1] != 3 or output.shape != target.shape or
            codes.shape != output.shape or codes.dtype != np.uint8 or not output.size):
        raise ValueError("Expected matching nonempty TxHxWx3 RGB frames and uint8 source codes")
    if not all(np.isfinite(a).all() and np.min(a) >= 0 for a in (output, target)):
        raise ValueError("Expected finite nonnegative display RGB in nits")


def errors(delta, mask):
    x = delta[mask]
    if not x.size:
        return {"pixels": 0, "bias": None, "mae_median": None, "p95": None}
    median, p95 = np.quantile(np.abs(x), [.5, .95])
    return {"pixels": int(x.size), "bias": float(np.median(x)),
            "mae_median": float(median), "p95": float(p95)}


def picture(output, target, codes, *, canonical=None):
    """Use one shared canonical source mask across paired transfer arms."""
    validate(output, target, codes)
    if canonical is not None and (canonical.shape != codes.shape or canonical.dtype != np.uint8):
        raise ValueError("Invalid canonical source")
    p, t = output @ W, target @ W
    top = codes.max(-1)
    mid = (top >= 40) & (top <= 110) & (p > 0) & (t > 0)
    delta = np.log2(np.maximum(p, 1e-6)) - np.log2(np.maximum(t, 1e-6))
    gain = -float(np.median(np.log2(p[mid]) - np.log2(t[mid]))) if mid.sum() >= 50 else None
    clipped_channels = ((codes if canonical is None else canonical) >= 250).sum(-1)
    highlight = (t >= 203) & (t <= 1000)
    primary = highlight & (clipped_channels == 0)
    bands = {"203_to_400": (t >= 203) & (t < 400), "400_to_1000": (t >= 400) & (t <= 1000),
             "above_1000": t > 1000}
    by_band = {b: {str(k): errors(delta, m & (clipped_channels == k)) for k in range(4)}
               for b, m in bands.items()}
    # Adjacent log-luminance steps within the region, both orientations.
    edges = []
    for axis in (1, 2):
        a, b = (np.swapaxes(x, axis, -1) for x in (delta, primary))
        edges.append(np.abs(np.diff(a, axis=-1))[b[..., 1:] & b[..., :-1]])
    edge = np.concatenate(edges)
    sat = primary & (np.ptp(target, axis=-1) >= .2 * target.max(-1))
    colour = hue = None
    if sat.any():
        from tools.step14_highlight_colour import ictcp
        ct, cp = (ictcp(a[sat])[:, 1:] * [.5, 1.] for a in (target, output))
        colour = float(np.median(720 * np.linalg.norm(cp - ct, axis=1)))
        valid = (np.linalg.norm(cp, axis=1) > 1e-6) & (np.linalg.norm(ct, axis=1) > 1e-6)
        if valid.any():
            cross = cp[:, 0] * ct[:, 1] - cp[:, 1] * ct[:, 0]
            hue = float(np.median(np.degrees(np.arctan2(np.abs(cross[valid]), (cp * ct).sum(1)[valid]))))
    return {"frames": len(p), "fit_pixels": int(mid.sum()), "gain_ev": gain,
            "raw_pu": pu_report(p, t), "aligned_pu": pu_report(p * 2.**gain, t) if gain is not None else None,
            "primary": errors(delta, primary), "bands": by_band, "saturated_pixels": int(sat.sum()),
            "median_colour_only_de_itp": colour, "median_itp_hue_degrees": hue,
            "contrast_error_p95_stops": float(np.quantile(edge, .95)) if edge.size else None}
