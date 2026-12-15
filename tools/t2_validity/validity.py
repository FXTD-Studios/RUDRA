"""T2: validity per observation (registered in reports/t2_validity/RESULTS.md, section 0; settings in section 1).

For every pixel x of frame t and a neighbour k brought onto t by the background motion H (T1's core corner tracker),
one class:
    STATIC   the background motion explains it: the only class T3 v1 averages
    SCENE    one reliable local motion other than the background's explains it (a mover, a flag): recorded, not used
    INVALID  nothing explains it, it falls outside k, or there is no background motion

It works on the half-size luma codes T1 uses (480 x 270 for a 960-wide frame), with steps that port to core: a
bilinear warp, a Gaussian, a dilation, a distance transform and block matching.

    f_t, f_k = prepare(codes_t), prepare(codes_k)      # 960-wide 8-bit RGB
    cls = classify(f_t, f_k, H)                         # H: t -> k (3 x 3), or None
"""
from __future__ import annotations

import hashlib
import json
import math
import sys
from dataclasses import dataclass, field
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO))
from rudra.qa.input_analysis import noise_sigma  # noqa: E402

INVALID, STATIC, SCENE = 0, 1, 2

# v1, section 1 of RESULTS.md: set on the pilot half only, frozen (hash f3895353477a) before its score half was opened.
SET_V1 = {"version": 1,
       "smooth_px": 1.0,        # the Gaussian G before the change test
       "tau": 3.5,              # z at most this: the change is within noise (26d's tau)
       "band_codes": 32,        # A1's noise estimate per band of t's luma
       "noise_floor": 0.5,      # codes, per frame: the floor of A1's noise
       "calib_min_px": 400,     # pixels a band needs for its own spread on the pair
       "sigma_min": 0.25,       # codes: the smallest spread of the smoothed difference (two frames' quantisation)
       "cap_a1": 2.0,           # the pair's spread is held under this many times A1's noise for the band
       "align_px": 0.1,         # px of misregistration allowed, in quadrature: H's error plus resampling
       "delta_px": 1.0,         # a pixel is informative if a shift this size would fail its test
       "inside_margin_px": 1,   # the warped point must land this far inside k
       "support_grid": [8, 5],  # the coarse grid of supported()
       "support_cell_min": 0.05,  # share of a cell that must be informative for it to count as textured
       "support_min": 0.5,      # share of textured cells H must explain before textureless pixels are decided
       "directions_min_flat": 2,     # a flat unclipped pixel needs decided pixels in at least this many directions
       "directions_min_clipped": 1,  # and a clipped one in at least this many
       "clip_margin_codes": 12,      # clipped on one side only: the other side this close below is consistent
       "seed_min_px": 4,        # failed tests count as evidence of motion only in patches of at least this many
       "rho_px": 2,             # an informative pixel within this of a failed test is not static
       "rho_clip_px": 6,        # an uninformative pixel (clipped or flat) needs no failed test within this
       "clip_code": 250,        # any channel at or above: clipped (the QA meter's clip)
       "block": 16, "step": 8,  # scene: block matching around H's prediction
       "search_px": 12, "flat_std": 2.0, "min_px": 8,
       "scene_share": 0.9,      # of a block's non-static pixels the local shift must explain
       "fb_px": 1.0,            # the check back from k must land this close
       "scene_min_px": 0.5}     # a shift closer than this to H's is the background, not a mover



# T2b (section 3): v1's settings plus the check that H explains the frame and T1e's support flag (section 5). The
# local planar refinement is kept in the code and switched off: it did not help on the dev clips (section 4).
SET = dict(SET_V1, **{
    "version": 2,
    "use_t1e": True,         # background motion from T1e: a homography flagged low-support is no background motion
    "refine": False,         # local planar refinement of the warp through H
    "directions_min_flat": 1,  # T1e's flag now handles the featureless-background case this guarded (section 5)
    "rho_clip_px": 4,
    "seed_min_px": 6,
    "tile_grid": [15, 9],    # tiles across and down (32 x 30 px at half size)
    "lk_iters": 5,           # Lucas-Kanade steps per tile
    "lk_min_eig": 0.5,       # (codes/px)^2: a tile needs this much structure in its weaker direction
    "r_max_px": 3.0,         # the largest refinement a tile may take
    "outlier_px": 0.5,       # a tile further than this from its neighbours' median is dropped
    "explain_min": 0.5})     # share of informative pixels the refined warp must explain, else the pair is invalid
SET_B = SET                  # T2b as frozen (97d89c42aa9a, section 5)

# T2c (section 7): T2b plus the local-motion veto.
SET = dict(SET_B, **{
    "version": 3,
    "veto": True,
    "veto_px": 1.0,          # a reliable local shift this far from H's prediction vetoes the block
    "veto_min_eig": 4.0,     # (codes/px)^2 per pixel: a block needs this much structure in its weaker direction
    "veto_search_px": 12,    # the search around H's prediction
    "veto_fb_px": 1.0,       # the match back must land this close
    "veto_explain": 0.8,     # share of the block the found shift must explain (change test) to count as reliable
    "veto_ratio": 3.0,       # H's prediction must leave at least this many times the found shift's mean squared z
    "veto_e_min": 2.0,       # and at least this mean squared z itself
    "ray_far_px": 24,        # a non-static first pixel further than this along a ray doesn't count
    "seed_min_px": 14,       # section 8: set on the dev clips
    "rho_clip_px": 3,
    "rho_px": 2})

def set_hash(s: dict = SET) -> str:
    return hashlib.sha256(json.dumps(s, sort_keys=True).encode()).hexdigest()[:12]


@dataclass
class Frame:
    g: np.ndarray                       # half-size luma codes, uint8
    clip: np.ndarray                    # half-size: any of its full-size pixels clipped in any channel
    sigma: np.ndarray = field(default=None)   # per luma code 0..255: A1's noise in codes (filled by prepare / noise)


def luma8_half(codes: np.ndarray) -> np.ndarray:
    """T1's luma: Rec.709 weights on the codes, halved by area, rounded (tools/step26d/motion_confidence.luma8)."""
    y = codes.astype(np.float32) @ np.float32([0.2126, 0.7152, 0.0722])
    h, w = y.shape
    return np.clip(np.round(cv2.resize(y, (w // 2, h // 2), interpolation=cv2.INTER_AREA)), 0, 255).astype(np.uint8)


def clip_half(codes: np.ndarray, s: dict = SET) -> np.ndarray:
    c = (codes.max(axis=-1) >= s["clip_code"]).astype(np.float32)
    h, w = c.shape
    return cv2.resize(c, (w // 2, h // 2), interpolation=cv2.INTER_AREA) > 0


def noise_curve(g: np.ndarray, s: dict = SET) -> np.ndarray:
    """A1's noise (Immerkaer) per band of luma, as a lookup over codes 0..255. A band with too few pixels takes the
    nearest measured band; with none measured, the whole frame's figure; never under the floor."""
    b = s["band_codes"]
    bands = list(range(0, 256, b))
    vals = [noise_sigma(g, (lo, lo + b)) for lo in bands]
    have = [i for i, v in enumerate(vals) if v is not None]
    if not have:
        whole = noise_sigma(g, None, min_pixels=100)
        vals = [whole if whole is not None else 0.0] * len(bands)
    else:
        vals = [vals[min(have, key=lambda j: abs(j - i))] if v is None else v for i, v in enumerate(vals)]
    lut = np.repeat(np.float32(vals), b)[:256]
    return np.maximum(lut, np.float32(s["noise_floor"]))


def prepare(codes: np.ndarray, s: dict = SET) -> Frame:
    f = Frame(luma8_half(codes), clip_half(codes, s))
    f.sigma = noise_curve(f.g, s)
    return f


def _kernel_norm(px: float) -> float:
    k = cv2.getGaussianKernel(int(2 * math.ceil(3 * px) + 1), px)
    return float(np.sqrt(((k @ k.T) ** 2).sum()))


def _disc(r: int) -> np.ndarray:
    return cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (2 * r + 1, 2 * r + 1))


def background_motion(f_t: Frame, f_k: Frame, s: dict = SET):
    """t -> k: T1's homography (core's corner tracker); with use_t1e, None when T1e flags it as following something
    compact (reports/t1_motion/RESULTS.md, sections 14 to 16)."""
    sys.path.insert(0, str(REPO / "tools" / "t1_motion"))
    if s.get("use_t1e"):
        import harden as hd
        H, info = hd.h_corner_e(f_t.g, f_k.g)
        return None if H is None or info["low_support"] else H
    import corner_cpp as cc
    return cc.h_corner(f_t.g, f_k.g)[0]


def warp_maps(H: np.ndarray, h: int, w: int) -> tuple[np.ndarray, np.ndarray]:
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float64)
    X = H[0, 0] * xx + H[0, 1] * yy + H[0, 2]
    Y = H[1, 0] * xx + H[1, 1] * yy + H[1, 2]
    Z = H[2, 0] * xx + H[2, 1] * yy + H[2, 2]
    return (X / Z).astype(np.float32), (Y / Z).astype(np.float32)


def change_z(f_t: Frame, warped: np.ndarray, inside: np.ndarray, both_clipped: np.ndarray,
             s: dict = SET, return_sig: bool = False):
    """|G(warped k) - G(t)| over its expected spread, and whether each pixel is informative (a shift of delta_px there
    would fail the test).

    The spread is calibrated on the pair itself, per band of t's luma: the robust spread (1.4826 x median) of the
    smoothed difference over the flatter half of the band's pixels (most of a frame follows the background, so the
    median is the background's). It is held between sigma_min and cap_a1 x A1's noise for the band (Immerkaer, two
    frames, the Gaussian's gain): A1 bounds it when the motion is wrong everywhere and the median itself is large.
    The alignment allowance is added in quadrature."""
    gt = f_t.g.astype(np.float32)
    wk = np.where(inside, warped, gt)                   # outside: t itself, so the border makes no change
    sp = s["smooth_px"]
    gs = cv2.GaussianBlur(gt, (0, 0), sp)
    d = cv2.GaussianBlur(wk, (0, 0), sp) - gs
    gx = cv2.Sobel(gs, cv2.CV_32F, 1, 0, ksize=3) / 8
    gy = cv2.Sobel(gs, cv2.CV_32F, 0, 1, ksize=3) / 8
    grad = np.sqrt(gx ** 2 + gy ** 2)
    a1 = f_t.sigma * np.float32(math.sqrt(2.0) * _kernel_norm(sp))       # per code
    b = s["band_codes"]
    band = f_t.g // b
    base = inside & ~both_clipped
    spread = np.full(256 // b, np.nan, np.float32)
    ad = np.abs(d)
    for i in range(len(spread)):
        m = base & (band == i)
        if m.sum() < s["calib_min_px"]:
            continue
        flat = m & (grad <= np.median(grad[m]))
        if flat.sum() >= s["calib_min_px"] // 2:
            spread[i] = 1.4826 * np.median(ad[flat])
    have = np.nonzero(np.isfinite(spread))[0]
    if have.size == 0:
        spread[:] = 1.4826 * np.median(ad[base]) if base.any() else s["sigma_min"]
    else:
        for i in range(len(spread)):
            if not np.isfinite(spread[i]):
                spread[i] = spread[have[np.argmin(np.abs(have - i))]]
    lut = np.repeat(spread, b)[:256]
    lut = np.clip(lut, s["sigma_min"], s["cap_a1"] * a1)
    sig = np.sqrt(lut[f_t.g] ** 2 + (s["align_px"] * grad) ** 2)
    sig = np.maximum(sig, 1e-6)
    if return_sig:
        return ad / sig, grad * s["delta_px"] >= s["tau"] * sig, sig
    return ad / sig, grad * s["delta_px"] >= s["tau"] * sig


def _scene(f_t: Frame, f_k: Frame, H: np.ndarray, cand: np.ndarray, s: dict) -> np.ndarray:
    """Blocks with enough non-static unclipped pixels: one shift around H's prediction, found by block matching and
    confirmed by matching back, that explains the block's non-static pixels and differs from H's."""
    h, w = f_t.g.shape
    B, st, S = s["block"], s["step"], s["search_px"]
    gt, gk = f_t.g.astype(np.float32), f_k.g.astype(np.float32)
    out = np.zeros((h, w), bool)
    sp, tau = s["smooth_px"], s["tau"]
    gain = math.sqrt(2.0) * _kernel_norm(sp)
    for y0 in range(0, h - B + 1, st):
        for x0 in range(0, w - B + 1, st):
            m = cand[y0:y0 + B, x0:x0 + B]
            if m.sum() < s["min_px"]:
                continue
            blk = gt[y0:y0 + B, x0:x0 + B]
            if blk.std() < s["flat_std"]:
                continue
            c = np.array([x0 + (B - 1) / 2, y0 + (B - 1) / 2, 1.0])
            p = H @ c
            px, py = p[0] / p[2], p[1] / p[2]
            # search window in k around H's prediction of the block's top-left corner
            ox, oy = int(round(px - (B - 1) / 2)) - S, int(round(py - (B - 1) / 2)) - S
            if ox < 0 or oy < 0 or ox + B + 2 * S > w or oy + B + 2 * S > h:
                continue
            res = cv2.matchTemplate(gk[oy:oy + B + 2 * S, ox:ox + B + 2 * S], blk, cv2.TM_SQDIFF)
            _, _, (bx, by), _ = cv2.minMaxLoc(res)
            dx, dy = float(bx), float(by)
            if 0 < bx < res.shape[1] - 1:
                a, b0, cc = res[by, bx - 1], res[by, bx], res[by, bx + 1]
                den = a - 2 * b0 + cc
                dx += 0.5 * (a - cc) / den if den > 0 else 0
            if 0 < by < res.shape[0] - 1:
                a, b0, cc = res[by - 1, bx], res[by, bx], res[by + 1, bx]
                den = a - 2 * b0 + cc
                dy += 0.5 * (a - cc) / den if den > 0 else 0
            qx, qy = ox + dx + (B - 1) / 2, oy + dy + (B - 1) / 2          # the block's centre found in k
            if math.hypot(qx - px, qy - py) <= s["scene_min_px"]:
                continue                                                  # H's own motion: not a mover
            # back from k: the patch found must lead back to the block, within fb_px
            patch = cv2.getRectSubPix(gk, (B, B), (float(qx), float(qy)))
            bx0, by0 = x0 - 2, y0 - 2
            if bx0 < 0 or by0 < 0 or bx0 + B + 4 > w or by0 + B + 4 > h:
                continue
            back = cv2.matchTemplate(gt[by0:by0 + B + 4, bx0:bx0 + B + 4], patch, cv2.TM_SQDIFF)
            _, _, (rx, ry), _ = cv2.minMaxLoc(back)
            if math.hypot(rx - 2, ry - 2) > s["fb_px"]:
                continue
            sig = f_t.sigma[f_t.g[y0:y0 + B, x0:x0 + B]] * gain
            d = cv2.GaussianBlur(patch, (0, 0), sp) - cv2.GaussianBlur(blk, (0, 0), sp)
            ok = np.abs(d) <= tau * np.maximum(sig, 1e-6)
            if (ok & m).sum() < s["scene_share"] * m.sum():
                continue
            out[y0:y0 + B, x0:x0 + B] |= ok & m
    return out


def surrounding(decided: np.ndarray, verdict: np.ndarray, far: int | None = None) -> tuple[np.ndarray, np.ndarray]:
    """For every pixel: in how many of the four directions a decided pixel lies (before the frame's edge), and whether
    the first one in each such direction has a true verdict. With `far`, a first pixel with a false verdict further
    than `far` px away doesn't count (neither as found nor as disagreeing): a lone false alarm far along a row of a
    flat area says nothing about this pixel."""
    h, w = decided.shape
    found = np.zeros((h, w), np.uint8)
    agree = np.ones((h, w), bool)
    for flip, axis in ((False, 1), (True, 1), (False, 0), (True, 0)):
        d = np.flip(decided, axis) if flip else decided
        v = np.flip(verdict, axis) if flip else verdict
        n = d.shape[axis]
        pos = np.arange(n).reshape((1, n) if axis == 1 else (n, 1))
        idx = np.where(d, pos, -1)
        last = np.maximum.accumulate(idx, axis=axis)
        prev = np.full_like(last, -1)                       # strictly before: shift by one
        if axis == 1:
            prev[:, 1:] = last[:, :-1]
            ok = np.take_along_axis(v, np.maximum(prev, 0), axis=1)
        else:
            prev[1:, :] = last[:-1, :]
            ok = np.take_along_axis(v, np.maximum(prev, 0), axis=0)
        has = prev >= 0
        if far is not None:
            dist = pos - prev
            has &= ok | (dist <= far)
        if flip:
            has, ok = np.flip(has, axis), np.flip(ok, axis)
        found += has.astype(np.uint8)
        agree &= ~has | ok
    return found, agree


def supported(informative: np.ndarray, within: np.ndarray, s: dict = SET) -> bool:
    """Whether H explains the textured content across the frame, not in one place only. On a coarse grid, a cell is
    textured if enough of it is informative, and supported if H explains most of its informative pixels. H that
    follows one mover over a featureless background explains its own cells only; then its verdict is not carried
    into the textureless pixels."""
    h, w = informative.shape
    cols, rows = s["support_grid"]
    textured = held = 0
    for r in range(rows):
        for c in range(cols):
            y0, y1 = r * h // rows, (r + 1) * h // rows
            x0, x1 = c * w // cols, (c + 1) * w // cols
            inf = informative[y0:y1, x0:x1]
            n = int(inf.sum())
            if n < s["support_cell_min"] * inf.size:
                continue
            textured += 1
            held += int((within[y0:y1, x0:x1] & inf).sum() >= 0.5 * n)
    return textured > 0 and held >= s["support_min"] * textured


def _nan_median3(R: np.ndarray) -> np.ndarray:
    rows, cols = R.shape
    out = np.full_like(R, np.nan)
    for r in range(rows):
        for c in range(cols):
            v = R[max(0, r - 1):r + 2, max(0, c - 1):c + 2].ravel()
            v = v[np.isfinite(v)]
            if v.size:
                out[r, c] = np.median(v)
    return out


def _fill(R: np.ndarray) -> np.ndarray:
    """Tiles without a value take the mean of their filled 4-neighbours, repeatedly; none at all: zero."""
    R = R.copy()
    if not np.isfinite(R).any():
        return np.zeros_like(R)
    while not np.isfinite(R).all():
        P = np.pad(R, 1, constant_values=np.nan)
        nb = np.stack([P[:-2, 1:-1], P[2:, 1:-1], P[1:-1, :-2], P[1:-1, 2:]])
        cnt = np.isfinite(nb).sum(0)
        mean = np.where(cnt > 0, np.nansum(nb, 0) / np.maximum(cnt, 1), np.nan)
        R = np.where(np.isfinite(R), R, mean)
    return R


def refine_maps(f_t: Frame, f_k: Frame, mx: np.ndarray, my: np.ndarray, s: dict = SET):
    """The local planar refinement (section 3): per tile, a translation fitted by Lucas-Kanade on the tile's
    informative pixels (t's gradient, robust to a mover by dropping residuals over 3 MAD after the first step),
    kept if the tile has structure in both directions and moves at most r_max; tiles far from their neighbours'
    median are dropped, the gaps filled from neighbours, and the field interpolated to every pixel."""
    h, w = f_t.g.shape
    cols, rows = s["tile_grid"]
    gt = f_t.g.astype(np.float32)
    gk = f_k.g.astype(np.float32)
    gs = cv2.GaussianBlur(gt, (0, 0), s["smooth_px"])
    gx = cv2.Sobel(gs, cv2.CV_32F, 1, 0, ksize=3) / 8
    gy = cv2.Sobel(gs, cv2.CV_32F, 0, 1, ksize=3) / 8
    m = s["inside_margin_px"]
    inside = (mx >= m) & (mx <= w - 1 - m) & (my >= m) & (my <= h - 1 - m)
    usable = inside & ~f_t.clip
    warped = cv2.remap(gk, mx, my, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
    _, informative = change_z(f_t, warped, inside, np.zeros_like(inside), s)
    usable &= informative
    gks = cv2.GaussianBlur(gk, (0, 0), s["smooth_px"])
    RX = np.full((rows, cols), np.nan)
    RY = np.full((rows, cols), np.nan)
    for r in range(rows):
        for c in range(cols):
            y0, y1 = r * h // rows, (r + 1) * h // rows
            x0, x1 = c * w // cols, (c + 1) * w // cols
            sel = usable[y0:y1, x0:x1]
            n = int(sel.sum())
            if n < 50:
                continue
            ax, ay = gx[y0:y1, x0:x1][sel].astype(np.float64), gy[y0:y1, x0:x1][sel].astype(np.float64)
            g0 = gs[y0:y1, x0:x1][sel].astype(np.float64)
            px, py = mx[y0:y1, x0:x1][sel], my[y0:y1, x0:x1][sel]
            keep = np.ones(n, bool)
            d = np.zeros(2)
            ok = True
            for it in range(s["lk_iters"]):
                wv = cv2.remap(gks, (px + d[0]).reshape(1, -1).astype(np.float32),
                               (py + d[1]).reshape(1, -1).astype(np.float32), cv2.INTER_LINEAR,
                               borderMode=cv2.BORDER_REPLICATE).ravel().astype(np.float64)
                e = g0 - wv
                if it == 1:
                    mad = 1.4826 * np.median(np.abs(e)) + 1e-6
                    keep = np.abs(e) <= 3 * mad
                a11, a12, a22 = (ax[keep] ** 2).sum(), (ax[keep] * ay[keep]).sum(), (ay[keep] ** 2).sum()
                nk = max(int(keep.sum()), 1)
                lmin = 0.5 * (a11 + a22 - math.sqrt((a11 - a22) ** 2 + 4 * a12 ** 2)) / nk
                if lmin < s["lk_min_eig"] or nk < 30:
                    ok = False
                    break
                b1, b2 = (ax[keep] * e[keep]).sum(), (ay[keep] * e[keep]).sum()
                det = a11 * a22 - a12 * a12
                step = np.array([(a22 * b1 - a12 * b2) / det, (a11 * b2 - a12 * b1) / det])
                d += step
                if np.hypot(*step) < 0.01:
                    break
            if ok and np.hypot(*d) <= s["r_max_px"]:
                RX[r, c], RY[r, c] = d
    med_x, med_y = _nan_median3(RX), _nan_median3(RY)
    far = np.hypot(RX - med_x, RY - med_y) > s["outlier_px"]
    RX[far], RY[far] = np.nan, np.nan
    accepted = float(np.isfinite(RX).mean())
    RX, RY = _fill(RX), _fill(RY)
    up_x = cv2.resize(RX.astype(np.float32), (w, h), interpolation=cv2.INTER_LINEAR)
    up_y = cv2.resize(RY.astype(np.float32), (w, h), interpolation=cv2.INTER_LINEAR)
    size = np.hypot(RX, RY)
    info = {"tiles_accepted": accepted, "refine_median_px": float(np.median(size)),
            "refine_p95_px": float(np.percentile(size, 95))}
    return mx + up_x, my + up_y, info


def veto_blocks(f_t: Frame, f_k: Frame, mx: np.ndarray, my: np.ndarray, sig: np.ndarray, s: dict):
    """The local-motion veto (section 7). On textured blocks, block matching around the map's prediction (sub-pixel,
    checked back); a reliable shift more than veto_px from the prediction marks the whole block (veto), and where
    the shift explains the block, its pixels are scene. Returns (veto, scene, blocks tested, blocks vetoed)."""
    h, w = f_t.g.shape
    B, st, S = s["block"], s["step"], s["veto_search_px"]
    gt, gk = f_t.g.astype(np.float32), f_k.g.astype(np.float32)
    sp, tau = s["smooth_px"], s["tau"]
    gs = cv2.GaussianBlur(gt, (0, 0), sp)
    gx = cv2.Sobel(gs, cv2.CV_32F, 1, 0, ksize=3) / 8
    gy = cv2.Sobel(gs, cv2.CV_32F, 0, 1, ksize=3) / 8
    xx2, yy2, xy = cv2.boxFilter(gx * gx, -1, (B, B)), cv2.boxFilter(gy * gy, -1, (B, B)), cv2.boxFilter(gx * gy, -1, (B, B))
    lmin = 0.5 * (xx2 + yy2 - np.sqrt((xx2 - yy2) ** 2 + 4 * xy ** 2))       # per pixel mean, at the block centre
    veto = np.zeros((h, w), bool)
    scene = np.zeros((h, w), bool)
    tested = fired = 0
    for y0 in range(0, h - B + 1, st):
        for x0 in range(0, w - B + 1, st):
            cy, cx = y0 + B // 2, x0 + B // 2
            if lmin[cy, cx] < s["veto_min_eig"]:
                continue
            px, py = float(mx[cy, cx]) - B // 2 + 0.5, float(my[cy, cx]) - B // 2 + 0.5   # predicted top-left (float)
            ox, oy = int(round(px)) - S, int(round(py)) - S
            if ox < 0 or oy < 0 or ox + B + 2 * S > w or oy + B + 2 * S > h:
                continue
            tested += 1
            blk = gt[y0:y0 + B, x0:x0 + B]
            res = cv2.matchTemplate(gk[oy:oy + B + 2 * S, ox:ox + B + 2 * S], blk, cv2.TM_SQDIFF)
            _, _, (bx, by), _ = cv2.minMaxLoc(res)
            dx, dy = float(bx), float(by)
            if 0 < bx < res.shape[1] - 1:
                a, b0, c = res[by, bx - 1], res[by, bx], res[by, bx + 1]
                den = a - 2 * b0 + c
                dx += 0.5 * (a - c) / den if den > 0 else 0
            if 0 < by < res.shape[0] - 1:
                a, b0, c = res[by - 1, bx], res[by, bx], res[by + 1, bx]
                den = a - 2 * b0 + c
                dy += 0.5 * (a - c) / den if den > 0 else 0
            qx, qy = ox + dx, oy + dy                                     # found top-left in k
            if math.hypot(qx - px, qy - py) <= s["veto_px"]:
                continue
            patch = cv2.getRectSubPix(gk, (B, B), (float(qx + (B - 1) / 2), float(qy + (B - 1) / 2)))
            bx0, by0 = x0 - 2, y0 - 2
            if bx0 < 0 or by0 < 0 or bx0 + B + 4 > w or by0 + B + 4 > h:
                continue
            back = cv2.matchTemplate(gt[by0:by0 + B + 4, bx0:bx0 + B + 4], patch, cv2.TM_SQDIFF)
            _, _, (rx, ry), _ = cv2.minMaxLoc(back)
            if math.hypot(rx - 2, ry - 2) > s["veto_fb_px"]:
                continue
            sg = sig[y0:y0 + B, x0:x0 + B]
            gb = cv2.GaussianBlur(blk, (0, 0), sp)
            d = cv2.GaussianBlur(patch, (0, 0), sp) - gb
            ok = np.abs(d) <= tau * sg
            if ok.mean() < s["veto_explain"]:
                continue
            # The block at H's own prediction must explain it clearly worse than the shift found: on a repeating
            # texture both fit, and the shift found is no evidence against H.
            pred = cv2.getRectSubPix(gk, (B, B), (float(px + (B - 1) / 2), float(py + (B - 1) / 2)))
            dh = cv2.GaussianBlur(pred, (0, 0), sp) - gb
            e_h = float(np.mean((dh / sg) ** 2))
            e_b = float(np.mean((d / sg) ** 2))
            if e_h < s["veto_ratio"] * e_b or e_h < s["veto_e_min"]:
                continue
            fired += 1
            # Only the pixels the shift explains better than H (by a noise unit): a block straddling a mover's edge
            # vetoes the mover's pixels, not the background's beside them.
            better = (dh ** 2 - d ** 2) > sg ** 2
            veto[y0:y0 + B, x0:x0 + B] |= better
            scene[y0:y0 + B, x0:x0 + B] |= ok & better
    return veto, scene, tested, fired


def classify(f_t: Frame, f_k: Frame, H: np.ndarray | None, s: dict = SET) -> np.ndarray:
    """One class per pixel of t for the observation from k (uint8: INVALID, STATIC, SCENE)."""
    return classify_ex(f_t, f_k, H, s)[0]


def classify_ex(f_t: Frame, f_k: Frame, H: np.ndarray | None, s: dict = SET):
    """classify(), with the map it judged (where each pixel of t is read in k: the warp through H, refined in T2b)
    and what the refinement and the frame check found."""
    h, w = f_t.g.shape
    cls = np.full((h, w), INVALID, np.uint8)
    info = {"rejected": False}
    if H is None:
        return cls, None, None, info
    mx, my = warp_maps(H, h, w)
    if s.get("refine"):
        mx, my, r = refine_maps(f_t, f_k, mx, my, s)
        info.update(r)
    m = s["inside_margin_px"]
    inside = (mx >= m) & (mx <= w - 1 - m) & (my >= m) & (my <= h - 1 - m)
    if not inside.any():
        return cls, mx, my, info
    warped = cv2.remap(f_k.g.astype(np.float32), mx, my, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
    clip_k = cv2.remap(f_k.clip.astype(np.uint8), mx, my, cv2.INTER_NEAREST, borderMode=cv2.BORDER_REPLICATE) > 0
    clipped = (f_t.clip | clip_k) & inside
    both_clipped = f_t.clip & clip_k
    z, informative, sig_pair = change_z(f_t, warped, inside, both_clipped, s, return_sig=True)
    # Clipped in both: the codes carry nothing to compare, so no evidence either way. Clipped in one only: a clipped
    # code says "at least the clip", so the other side within clip_margin codes of it is consistent with it.
    one_clipped = clipped & ~both_clipped
    gt = f_t.g.astype(np.float32)
    within = (z <= s["tau"]) | both_clipped | (one_clipped & (np.abs(warped - gt) <= s["clip_margin_codes"]))
    # Evidence of motion: any pixel whose change test fails. A clipped pixel of t that lands on unclipped detail in k
    # (or the reverse) fails it too, and says the clipped area moved.
    seeds = (inside & ~within).astype(np.uint8)
    if s["seed_min_px"] > 1:   # a lone failure is noise; motion fails in patches
        n, lab, stats, _ = cv2.connectedComponentsWithStats(seeds, connectivity=8)
        keep = stats[:, cv2.CC_STAT_AREA] >= s["seed_min_px"]
        keep[0] = False
        seeds = keep[lab].astype(np.uint8)
    informative &= inside & ~clipped
    veto = veto_scene = None
    if s.get("veto"):
        veto, veto_scene, tested, fired = veto_blocks(f_t, f_k, mx, my, sig_pair, s)
        info.update({"veto_tested": tested, "veto_fired": fired})
        seeds = (seeds.astype(bool) | (veto & inside)).astype(np.uint8)
        within = within & ~veto
    if s.get("explain_min", 0) > 0 and informative.any() and \
            (within & informative).sum() < s["explain_min"] * informative.sum():
        info["rejected"] = True              # the warp does not explain the frame: no observation of this pair is used
        return cls, mx, my, info
    static_u = informative & within & (cv2.dilate(seeds, _disc(s["rho_px"])) == 0)
    # Uninformative pixels (clipped, or too flat for a delta_px shift to show) inherit a verdict only from the evidence
    # around them: their own test passes, no failed test lies within rho_clip, and along each of the four directions
    # (left, right, up, down) the first decided pixel is static, with decided pixels found in at least two of them.
    # Decided: an informative pixel (static or not), or any pixel whose test failed (not static).
    blind = inside & ~informative
    static_c = np.zeros((h, w), bool)
    decided = informative | (seeds > 0)
    if blind.any() and decided.any() and supported(informative, within, s):
        near_ok = cv2.dilate(seeds, _disc(s["rho_clip_px"])) == 0
        found, agree = surrounding(decided, static_u, s.get("ray_far_px"))
        # A clipped area's rim is the highlight's own edge; a flat area's nearest edge may belong to anything (a mover
        # passing over a featureless sky), so a flat pixel needs agreement from more directions.
        need = np.where(clipped, s["directions_min_clipped"], s["directions_min_flat"])
        static_c = blind & within & near_ok & (found >= need) & agree
    static = static_u | static_c
    cls[static] = STATIC
    cand = inside & ~clipped & ~static
    if cand.any():
        cls[_scene(f_t, f_k, H, cand, s) & cand] = SCENE
        if veto_scene is not None:
            cls[veto_scene & cand] = SCENE
    cls[~inside] = INVALID
    return cls, mx, my, info
