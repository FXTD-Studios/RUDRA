"""Controlled truth diagnostic only. Never substitutes a verdict in the shipped QA meter."""
import cv2
import numpy as np

from rudra.qa.hdr_qa import _Hist, load_config
from tools.h0.metrics import W, validate


def clipped_control(output, target, codes, *, cuts=()):
    """Display-linear RGB nits, supplied cut indices. Truth determines eligibility."""
    validate(output, target, codes)
    cfg = load_config()
    width = cfg["temporal_analysis_width"]
    h, w = codes.shape[1:3]
    size = (width, int(round(h * width / w / 2) * 2)) if w > width else (w, h)

    def small(frame):
        return cv2.resize(frame, size, interpolation=cv2.INTER_AREA) if w > width else frame

    hist = _Hist()
    active = invalid = eligible = 0
    change_errors, ref_changes, out_changes = [], [], []
    previous = None
    for i, (o, t, c) in enumerate(zip(output, target, codes)):
        y = small((o.astype(np.float32) @ W.astype(np.float32)))
        rgb = small(t.astype(np.float64))
        ct = small(c)
        if previous is not None and i not in cuts:
            py, old, pc = previous
            candidate = ((ct.max(-1) >= cfg["band_lower_codes"]["clipped"]) &
                         (np.abs(ct.astype(np.int16) - pc).max(-1) <= cfg["still_codes_clipped"]))
            eligible += int(candidate.sum())
            ok = (y > 0) & (py > 0)
            invalid += int((candidate & ~ok).sum())
            d_rgb = np.abs(np.log2(np.maximum(rgb, 1e-6)) - np.log2(np.maximum(old, 1e-6)))
            quiet = cv2.dilate(d_rgb.max(-1), np.ones((3, 3), np.uint8)) <= .01
            stationary = candidate & ok & quiet
            changing = candidate & ok & ~quiet
            if stationary.any():
                active += 1
                hist.add(np.abs(np.log2(y[stationary]) - np.log2(py[stationary])))
            if changing.any():
                dt = (np.log2(np.maximum(rgb[changing] @ W, 1e-6)) -
                      np.log2(np.maximum(old[changing] @ W, 1e-6)))
                do = np.log2(y[changing]) - np.log2(py[changing])
                change_errors.append(np.abs(do - dt))
                ref_changes.append(dt)
                out_changes.append(do)
        previous = y, rgb, ct
    enough = hist.n >= cfg["temporal_min_pixels"] and active >= 12
    q = hist.quantile(.95)
    verdict = "NOT_MEASURED"
    if enough:
        verdict = "FAIL" if q > cfg["flicker_still_p95_max_stops"] else "PASS"
    if invalid:
        verdict = "INVALID"
    dynamic = {"pixels": 0}
    if change_errors:
        dt, do = np.concatenate(ref_changes), np.concatenate(out_changes)
        dynamic = {"pixels": len(dt), "error_p95": float(np.quantile(np.concatenate(change_errors), .95)),
                   "signed_gain": float(do @ dt / (dt @ dt)) if dt @ dt > 0 else None,
                   "wrong_direction": float(np.mean(do * dt < 0)),
                   "correlation": float(np.corrcoef(dt, do)[0, 1]) if dt.std() and do.std() else None}
    return {"static_verdict": verdict, "static_p95": q, "static_pixels": hist.n, "static_pairs": active,
            "invalid_pixels": invalid, "eligible": eligible, "dynamic": dynamic}


def settling(signal, end, target):
    """Log-luminance ROI and independently rendered equilibrium. None means right censored."""
    a = np.asarray(signal, dtype=np.float64)
    if a.ndim != 1 or not 0 <= end < a.size or not np.isfinite(a).all() or not np.isfinite(target):
        raise ValueError("Invalid step response")
    off = np.flatnonzero(np.abs(a[end:] - target) > .01)
    lag = int(off[-1] + 1) if off.size else 0
    return lag if len(a) - end - lag >= 12 else None


def lag_check(baseline, candidate, end, target):
    if len(baseline) != len(candidate):
        raise ValueError("Unpaired responses")
    a, b = (settling(x, end, target) for x in (baseline, candidate))
    if a is None or b is None:
        return {"verdict": "INCONCLUSIVE", "added_frames": None}
    return {"verdict": "PASS" if b - a <= 2 else "FAIL", "added_frames": b - a}
