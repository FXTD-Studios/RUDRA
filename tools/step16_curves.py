#!/usr/bin/env python3
"""1.5 Step 16: the open SDR curves the training pairs were made with, and their exact inverses
(configs/experiments/step16_source_curve_1_5.json).

The forward curves are the pairs renderer itself (pipeline/sdr_paths.py render_codes, family "mix:v2", and the
curves of pipeline/sdr_render.py it calls); nothing here re-implements them. The inverses take the SDR's codes
(float 0..1, R'G'B', as the pair stores them) back to scene-linear Rec.709 light with diffuse white 1.0, at the
exposure the SDR was rendered at (one exposure scale per shot is left open: the scorer fits it on the mid-tones).

  curve       forward (as rendered)                                inverse
  ----------  ---------------------------------------------------  ---------------------------------------------
  clip        display = min(x, 1), BT.1886 encode                  code^2.4                 (= BT.1886, exact)
  bt1886      the app's BT.1886 (core/source_curve.cpp), own codes code^2.4                 (exact)
  shoulder    the app's 1.5 default (BT.1886 shoulder)             code^2.4 * 2^(2 t^3), t above code 165 (exact)
  reinhard    x (1 + x / W^2) / (1 + x), W = "white"               root of a quadratic       (exact)
  hable       h(2x) / h(W), Hable's rational filmic                root of a quadratic       (exact)
  agx         RUDRA's AgX-like log2 sigmoid ^ 2.2 ("contrast")     closed form (logit)       (exact)
  camera_log  RUDRA's log-to-709 sigmoid ^ 2.4 ("contrast")        closed form (logit)       (exact)
  bt2390      PQ master (white 203 nits, clipped at its peak P), ITU-R BT.2390 EETF to 100 nits on max(R,G,B),
              hue kept by the ratio                                EETF inverted by bisection on its monotone
                                                                   Hermite segment, applied on max(R,G,B)
  aces1/aces2 OpenColorIO's built-in ACES 1.3 SDR Video and ACES 2.0 SDR 100 nits (Rec.709) view transforms
                                                                   the same OCIO transform run in its inverse
                                                                   direction (OCIO's own analytic inverse)

The display encodings: hable / agx / reinhard were written as sRGB (70 %) or BT.1886 (30 %); every other path as
BT.1886 (2.4); the ACES views carry their own BT.1886 encoding. A candidate is (curve, parameter, encoding).

The AgX here is RUDRA's own sigmoid (pipeline/sdr_render.py curve_agx): only the two ends of its log2 range
(-12.47, 4.03) come from Troy Sobotka's AgX configuration; no AgX LUT, matrix or code is copied (licence check,
2 Dec 2026, in the registration).

numpy only, plus PyOpenColorIO for the two ACES candidates.
"""
from __future__ import annotations

import sys
from functools import lru_cache
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from pipeline import sdr_paths  # noqa: E402

SHOULDER_KNEE_CODE = 165.0 / 255.0        # core/source_curve.hpp kShoulderKneeCode
SHOULDER_STOPS = 2.0                      # kShoulderStops
NEAR_WHITE = (230, 250)                   # the codes "near-white" means in the gate (code 255 is the clip bucket)
MID_CODES = (40, 110)                     # the scorer's mid-tones (tools/step9_baselines.py MID)
EQUIV_STOPS = 0.1                         # gate part (1): an inverse within 0.1 stop on near-white counts as right

# The curves of the registration, in its order; camera_log (RUDRA's stand-in, in the pairs and in the app's
# picker) is a candidate too but is not one of the registered open curves (reported, not gated).
GATED_CURVES = ("aces1", "aces2", "bt2390", "hable", "reinhard", "agx", "clip")
FAMILIES = GATED_CURVES + ("camera_log",)
APP_CURVES = ("bt1886", "shoulder")       # no pair is made with these; candidates and the fallback

# Parameter grids (the renderer draws white U(4, 16), contrast U(0.8, 1.25), master peak 1000 / 4000).
WHITES = (4.0, 5.66, 8.0, 11.2, 16.0)
CONTRASTS = (0.8, 1.0, 1.25)
PEAKS = (1000.0, 4000.0)


# ----------------------------------------------------------------------------------------------- display decode
def srgb_eotf(v):
    v = np.clip(np.asarray(v, np.float64), 0.0, 1.0)
    return np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4)


def decode(codes, oetf: str):
    """Encoded SDR 0..1 -> display light 0..1 (inverse of sdr_paths._encode)."""
    if oetf == "srgb":
        return srgb_eotf(codes)
    return np.clip(np.asarray(codes, np.float64), 0.0, 1.0) ** 2.4


# ----------------------------------------------------------------------------------------------- curve inverses
def inv_reinhard(d, white):
    """x (1 + x / W^2) / (1 + x) = d  ->  x^2 / W^2 + (1 - d) x - d = 0, the root >= 0."""
    d = np.clip(d, 0.0, 1.0)
    a = 1.0 / (white * white)
    b = 1.0 - d
    return (-b + np.sqrt(b * b + 4.0 * a * d)) / (2.0 * a)


_HA, _HB, _HC, _HD, _HE, _HF = 0.15, 0.50, 0.10, 0.20, 0.02, 0.30


def _hable_h(v):
    return (v * (_HA * v + _HC * _HB) + _HD * _HE) / (v * (_HA * v + _HB) + _HD * _HF) - _HE / _HF


def inv_hable(d, white):
    """h(2x) / h(W) = d: with z = d h(W) + e/f, a(1-z) v^2 + b(c-z) v + d(e - z f) = 0, v = 2x, the root >= 0."""
    d = np.clip(d, 0.0, 1.0)
    z = d * _hable_h(white) + _HE / _HF
    qa = _HA * (1.0 - z)
    qb = _HB * (_HC - z)
    qc = _HD * (_HE - z * _HF)
    disc = np.sqrt(np.maximum(qb * qb - 4.0 * qa * qc, 0.0))
    # qa > 0 over the curve's range (z < 1: h < 1 - e/f); the larger root is the increasing branch
    v = np.where(np.abs(qa) > 1e-12, (-qb + disc) / (2.0 * np.where(np.abs(qa) > 1e-12, qa, 1.0)), -qc / qb)
    return np.maximum(v, 0.0) / 2.0


def _logit(s):
    s = np.clip(s, 1e-15, 1.0 - 1e-15)
    return np.log(s / (1.0 - s))


def inv_agx(d, contrast):
    """sdr_render.curve_agx: t = (log2 x - lo) / (hi - lo); s = sigmoid((t - 0.6) 10 c); d = ((s - s0)/(s1 - s0))^2.2."""
    lo, hi = -12.47, 4.03
    k = 10.0 * contrast
    s0, s1 = 1.0 / (1.0 + np.exp(0.6 * k)), 1.0 / (1.0 + np.exp(-0.4 * k))
    u = np.clip(d, 0.0, 1.0) ** (1.0 / 2.2)
    t = np.clip(0.6 + _logit(s0 + u * (s1 - s0)) / k, 0.0, 1.0)
    x = np.exp2(lo + t * (hi - lo))
    return np.where(u <= 0.0, 0.0, x)


def inv_camera_log(d, contrast):
    """sdr_render.curve_camera_log: lg = log2(x / 0.18) / 14 + 0.5; s = sigmoid((lg - 0.5) 7 c); d = (...)^2.4."""
    k = 7.0 * contrast
    s0, s1 = 1.0 / (1.0 + np.exp(0.5 * k)), 1.0 / (1.0 + np.exp(-0.5 * k))
    u = np.clip(d, 0.0, 1.0) ** (1.0 / 2.4)
    lg = np.clip(0.5 + _logit(s0 + u * (s1 - s0)) / k, 0.0, 1.0)
    x = 0.18 * np.exp2((lg - 0.5) * 14.0)
    return np.where(u <= 0.0, 0.0, x)


def inv_bt2390_eetf(target_nits, master_peak, target_peak=100.0):
    """sdr_paths.bt2390_eetf inverted (master black 0, target black 0, so e3 = e2): below KS the EETF is the
    identity in PQ; above it a Hermite spline rising from KS to maxLum, inverted by bisection (60 halvings)."""
    lw = sdr_paths.pq_encode(master_peak)
    max_lum = sdr_paths.pq_encode(target_peak) / lw
    ks = 1.5 * max_lum - 0.5
    e2 = np.minimum(sdr_paths.pq_encode(np.asarray(target_nits, np.float64)) / lw, max_lum)

    def spline(t):
        return ((2 * t ** 3 - 3 * t ** 2 + 1) * ks + (t ** 3 - 2 * t ** 2 + t) * (1 - ks)
                + (-2 * t ** 3 + 3 * t ** 2) * max_lum)

    lo, hi = np.zeros_like(e2), np.ones_like(e2)
    for _ in range(60):
        mid = 0.5 * (lo + hi)
        below = spline(mid) < e2
        lo, hi = np.where(below, mid, lo), np.where(below, hi, mid)
    e1 = np.where(e2 < ks, e2, ks + 0.5 * (lo + hi) * (1.0 - ks))
    return sdr_paths.pq_decode(e1 * lw)


def inv_bt2390(display_rgb, master_peak):
    """sdr_paths.path_bt2390 inverted: the max of R, G, B in nits back through the EETF, all three scaled by it."""
    nits = np.clip(display_rgb, 0.0, 1.0) * 100.0
    m = nits.max(axis=-1, keepdims=True)
    src = inv_bt2390_eetf(m, master_peak)
    ratio = np.where(m > 1e-9, src / np.maximum(m, 1e-9), 1.0)
    return nits * ratio / sdr_paths.DIFFUSE_WHITE_NITS


@lru_cache(maxsize=None)
def _ocio_inverse(name: str):
    import PyOpenColorIO as ocio
    config, display, view = sdr_paths.OCIO_PATHS[name]
    cfg = ocio.Config.CreateFromBuiltinConfig(config)
    t = ocio.DisplayViewTransform(src="Linear Rec.709 (sRGB)", display=display, view=view,
                                  direction=ocio.TRANSFORM_DIR_INVERSE)
    return cfg.getProcessor(t).getDefaultCPUProcessor()


def inv_aces(codes, name: str):
    img = np.ascontiguousarray(np.clip(codes, 0.0, 1.0), np.float32).copy()
    shape = img.shape
    img = img.reshape(-1, 3).copy()
    _ocio_inverse(name).applyRGB(img)
    return np.maximum(img.reshape(shape).astype(np.float64), 0.0)


def ocio_errors() -> dict:
    """{"aces1" / "aces2": the error building its inverse}; empty when both build."""
    errs = {}
    for name in ("aces1", "aces2"):
        try:
            _ocio_inverse(name)
        except Exception as e:   # no PyOpenColorIO, or an OCIO without that built-in config
            errs[name] = f"{type(e).__name__}: {e}"
    return errs


def ocio_ok() -> bool:
    return not ocio_errors()


def inv_shoulder(codes):
    c = np.clip(np.asarray(codes, np.float64), 0.0, 1.0)
    t = np.clip((c - SHOULDER_KNEE_CODE) / (1.0 - SHOULDER_KNEE_CODE), 0.0, 1.0)
    return c ** 2.4 * np.exp2(SHOULDER_STOPS * t ** 3)


# ----------------------------------------------------------------------------------------------- candidates
def candidate_id(c: dict) -> str:
    p = c.get("param")
    return c["curve"] + ("" if p is None else f":{p:g}") + ("" if c.get("oetf", "bt1886") == "bt1886" else f":{c['oetf']}")


def parse_candidate(cid: str) -> dict:
    parts = cid.split(":")
    c = {"curve": parts[0], "param": None, "oetf": "bt1886"}
    for p in parts[1:]:
        if p in ("srgb", "bt1886"):
            c["oetf"] = p
        else:
            c["param"] = float(p)
    return c


def candidates() -> list[dict]:
    """Every inverse the detector may choose, the app's two curves included."""
    out = []
    for oetf in ("bt1886", "srgb"):
        out += [{"curve": "hable", "param": w, "oetf": oetf} for w in WHITES]
        out += [{"curve": "reinhard", "param": w, "oetf": oetf} for w in WHITES]
        out += [{"curve": "agx", "param": c, "oetf": oetf} for c in CONTRASTS]
    out += [{"curve": "camera_log", "param": c, "oetf": "bt1886"} for c in CONTRASTS]
    out += [{"curve": "bt2390", "param": p, "oetf": "bt1886"} for p in PEAKS]
    out += [{"curve": n, "param": None, "oetf": "bt1886"} for n in ("aces1", "aces2", "clip", "bt1886", "shoulder")]
    return out


def candidate_of_recipe(recipe: dict) -> dict:
    """The exact inverse of a pair's own recipe (sdr_render in its meta json), its true parameters kept."""
    path, prm = recipe["path"], recipe.get("params") or {}
    oetf = sdr_paths.sdr_encoding_of(recipe, "bt1886")
    if path in ("hable", "reinhard"):
        return {"curve": path, "param": float(prm.get("white", 11.2 if path == "hable" else 6.0)), "oetf": oetf}
    if path in ("agx", "camera_log"):
        return {"curve": path, "param": float(prm.get("contrast", 1.0)), "oetf": oetf}
    if path == "bt2390":
        return {"curve": "bt2390", "param": float(prm.get("master_peak", 1000.0)), "oetf": "bt1886"}
    if path in ("aces1", "aces2", "clip"):
        return {"curve": path, "param": None, "oetf": "bt1886"}
    raise ValueError(f"no open inverse for SDR path {path!r}")


def invert(codes: np.ndarray, cand: dict) -> np.ndarray:
    """SDR codes (..., 3) float 0..1 -> scene-linear Rec.709 (diffuse white 1.0, at the render's exposure), float32."""
    curve, p, oetf = cand["curve"], cand.get("param"), cand.get("oetf", "bt1886")
    codes = np.asarray(codes, np.float64)
    if curve in ("aces1", "aces2"):
        out = inv_aces(codes, curve)
    elif curve in ("clip", "bt1886"):
        out = decode(codes, "bt1886")
    elif curve == "shoulder":
        out = inv_shoulder(codes)
    elif curve == "bt2390":
        out = inv_bt2390(decode(codes, "bt1886"), p)
    else:
        d = decode(codes, oetf)
        out = {"reinhard": inv_reinhard, "hable": inv_hable, "agx": inv_agx, "camera_log": inv_camera_log}[curve](d, p)
    return out.astype(np.float32)


# ----------------------------------------------------------------------------------------------- equivalence
def neutral_curve(cand: dict, codes8=np.arange(256)) -> np.ndarray:
    """log2 of the inverse of a grey code ramp, put on the mid-tone exposure (median over codes 40-110 at 0)."""
    c = (np.asarray(codes8, np.float64) / 255.0)[:, None].repeat(3, 1)
    y = invert(c, cand).astype(np.float64) @ np.array([0.2126, 0.7152, 0.0722])
    lg = np.log2(np.maximum(y, 1e-12))
    return lg - np.median(lg[MID_CODES[0]:MID_CODES[1] + 1])


def near_white_stops(a: dict, b: dict) -> float:
    """Gate part (1)'s distance: the largest gap between two inverses over codes 230-250 (grey), each on the
    mid-tone exposure, in stops."""
    lo, hi = NEAR_WHITE
    return float(np.max(np.abs(neutral_curve(a)[lo:hi + 1] - neutral_curve(b)[lo:hi + 1])))


def detection_right(chosen: dict, truth: dict) -> bool:
    """Gate part (1): the right curve, or a curve whose inverse is within 0.1 stop of the truth's on near-white."""
    if chosen["curve"] == truth["curve"] or {chosen["curve"], truth["curve"]} == {"clip", "bt1886"}:
        return True   # clip encoded BT.1886 is BT.1886: one inverse
    return near_white_stops(chosen, truth) <= EQUIV_STOPS


if __name__ == "__main__":
    for c in candidates():
        nc = neutral_curve(c) if (c["curve"] not in ("aces1", "aces2") or ocio_ok()) else None
        if nc is not None:
            print(f"{candidate_id(c):24s} code 230 {nc[230]:+6.2f}  250 {nc[250]:+6.2f}  255 {nc[255]:+6.2f} stops over mid")
