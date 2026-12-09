"""Emulated trim pass (1.5 checklist row 22): SDR made from an HDR master the way a Dolby Vision trim pass makes it.
For training and measurement only: nothing in the app uses this module.

The tone curve has the form of SMPTE ST 2094-10's (Dolby's published) tone curve, in the PQ domain:

    y = (c1 + c2 x^n) / (1 + c3 x^n),   x = PQ(HDR luminance), y = PQ(SDR luminance)

through three anchors (x1, y1), (x2, y2), (x3, y3). The x's are read from the HDR shot itself, as Dolby Vision's
analysis reads its level-1 metadata: x1 = PQ of the shot's 0.1 % luminance, x2 = its mean PQ luminance, x3 = PQ of its
max luminance, over every pixel of the shot's frames at 256 px wide (cv2.INTER_AREA). y1 = PQ(0.01 nits). The style,
one per shot like a colourist's trim, sets the rest: y2 = a x2 + b + r, y3 and n.

The 24 styles are the development titles' own (Cosmos Laundromat, Nocturne, Sparks), each fitted to Netflix's real
trim pass against its HDR master (configs/trim_pass_styles_1_5.json; reports/row22/emulator.md). Fitted that way the
curve explains the real trim pass to 0.21 stop RMS of SDR light, against 0.38 for the BT.1886 shoulder's own curve.

Colour: the luminance is mapped, each pixel's RGB scaled with it (hue and saturation kept), negatives clipped, then a
pixel over SDR white is pulled toward its own luminance just enough to fit (hue kept, saturation given up). The SDR is
BT.709 light on a 100-nit BT.1886 display (gamma 2.4, black 0); emulate() returns its display codes, 0..1.
"""
from __future__ import annotations

import json
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
STYLES = REPO / "configs" / "trim_pass_styles_1_5.json"

M1, M2, C1, C2, C3 = 0.1593017578125, 78.84375, 0.8359375, 18.8515625, 18.6875
W2020 = np.array([0.2627, 0.6780, 0.0593])
M2020_709 = np.linalg.inv(np.array([[0.6274, 0.3293, 0.0433], [0.0691, 0.9195, 0.0114], [0.0164, 0.0880, 0.8956]]))
SDR_WHITE_NITS = 100.0
ANCHOR_WIDTH = 256          # the width the anchors (and the styles' fits) are read at


def pq(nits):
    """SMPTE ST 2084 inverse EOTF: nits -> PQ code 0..1."""
    y = np.clip(np.asarray(nits, np.float64) / 10000.0, 0.0, 1.0) ** M1
    return ((C1 + C2 * y) / (1.0 + C3 * y)) ** M2


def ipq(e):
    """SMPTE ST 2084 EOTF: PQ code 0..1 -> nits."""
    e = np.clip(np.asarray(e, np.float64), 0.0, 1.0) ** (1.0 / M2)
    return 10000.0 * (np.maximum(e - C1, 0.0) / (C2 - C3 * e)) ** (1.0 / M1)


def load_styles(path: Path = STYLES) -> dict:
    return json.loads(Path(path).read_text(encoding="utf-8"))


def anchors_of(lums) -> tuple[float, float, float]:
    """x1, x2, x3 from a shot's luminance frames (nits, BT.2020 weights, at ANCHOR_WIDTH wide): every pixel."""
    flat = np.concatenate([np.asarray(l, np.float64).ravel() for l in lums])
    return float(pq(np.percentile(flat, 0.1))), float(np.mean(pq(flat))), float(pq(flat.max()))


def targets(anchors, style: dict, law: dict, y1_nits: float = 0.01):
    """(y1, y2, y3, n) for this shot under this style, or None when the curve would not be a tone curve here
    (anchors out of order, or not monotone between x1 and x3)."""
    x1, x2, x3 = anchors
    y1 = float(pq(y1_nits))
    y2 = law["a"] * x2 + law["b"] + style["r"]
    y3, n = style["y3"], style["n"]
    if not (x1 < x2 < x3 and y1 < y2 < y3 and n > 0):
        return None
    try:
        g = np.linspace(x1, x3, 257)
        y = tone(g, anchors, (y1, y2, y3, n))
    except np.linalg.LinAlgError:
        return None
    if not np.all(np.isfinite(y)) or np.any(np.diff(y) < -1e-9):
        return None
    return y1, y2, y3, n


def coeffs(anchors, tg) -> np.ndarray:
    """c1, c2, c3 of the curve through the three anchors, at contrast n."""
    x = np.asarray(anchors, np.float64) ** tg[3]
    y = np.asarray(tg[:3], np.float64)
    return np.linalg.solve(np.stack([np.ones(3), x, -x * y], 1), y)


def tone(x, anchors, tg):
    """PQ in -> PQ out."""
    c1, c2, c3 = coeffs(anchors, tg)
    xn = np.clip(np.asarray(x, np.float64), 0.0, 1.0) ** tg[3]
    return (c1 + c2 * xn) / (1.0 + c3 * xn)


def emulate(rgb2020_nits: np.ndarray, anchors, tg) -> np.ndarray:
    """HDR (..., 3) linear BT.2020 in nits -> the emulated trim pass's BT.709 display codes (..., 3), 0..1, float32."""
    rgb = np.maximum(np.asarray(rgb2020_nits, np.float64), 0.0)
    Y = rgb @ W2020
    L = np.clip(ipq(np.clip(tone(pq(Y), anchors, tg), 0.0, 1.0)), 0.0, SDR_WHITE_NITS) / SDR_WHITE_NITS
    ratio = np.where(Y > 1e-9, L / np.maximum(Y, 1e-9), 0.0)
    out = np.maximum((rgb @ M2020_709.T) * ratio[..., None], 0.0)
    m = out.max(-1)
    Lc = np.clip(L, 0.0, 1.0)[..., None]
    t = np.where(m > 1.0, np.clip((1.0 - Lc[..., 0]) / np.maximum(m - Lc[..., 0], 1e-9), 0.0, 1.0), 1.0)[..., None]
    out = Lc + t * (out - Lc)
    return (np.clip(out, 0.0, 1.0) ** (1.0 / 2.4)).astype(np.float32)


def quantize(codes: np.ndarray, bits: int = 8) -> np.ndarray:
    q = float(2 ** bits - 1)
    return (np.round(np.clip(codes, 0.0, 1.0) * q) / q).astype(np.float32)


def draw_style(rng: np.random.Generator, styles: list, jitter: dict | None = None) -> dict:
    """One of the styles, picked uniformly; jitter (PQ for r and y3, log for n) widens them a little if given."""
    s = dict(styles[int(rng.integers(len(styles)))])
    if jitter:
        s["r"] = s["r"] + rng.normal(0.0, jitter.get("r", 0.0))
        s["y3"] = s["y3"] + rng.normal(0.0, jitter.get("y3", 0.0))
        s["n"] = s["n"] * float(np.exp(rng.normal(0.0, jitter.get("n", 0.0))))
    return s
