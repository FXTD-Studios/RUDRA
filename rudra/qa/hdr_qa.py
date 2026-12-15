"""The HDR QA reference meter (2.0 milestones M1 and M4, docs/roadmap/RUDRA_HDR_QA_SPEC.md).

One report per render that says what was measured about the picture, how sure RUDRA is of what it rebuilt, and which
parts were inferred rather than read from the source. Every value sits in one of four sections, and the section is
part of the schema:

    source     what the input says about itself (read, not computed from the render)
    measured   properties of the rendered pixels, computed exactly
    estimated  RUDRA's own constraint scores (rudra.confidence is not a calibrated probability)
    inferred   how much of the picture was extrapolated or generated; never called "recovered"

It reads frames one at a time and keeps only what the next frame needs, so a long shot fits in memory. It changes no
render and nothing in the app; it is the reference a native port (M2) will be held to by goldens.

    python -m rudra.qa.hdr_qa RENDER_DIR --primaries ap1 --unit-nits 203 --referred scene \\
        [--source-dir FRAMES [--source-transfer gamma24 --source-primaries rec709]] \\
        [--declared-maxcll N --declared-maxfall N --declared-referred display] \\
        [--peak-nits 1000] [--cuts 0,48] [--first N --count N] [--out DIR]

numpy, OpenCV (the package's own dependency) and the torch-free delivery layer only.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import re
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Any

import numpy as np

from ..delivery import colorspace, metadata

SCHEMA = "rudra.hdr_qa"
VERSION = 2   # 2: M4's source-relative exposure flicker and structure and detail (12 Dec 2026)
DIFFUSE_WHITE_NITS = 203.0   # core/color.hpp kDiffuseWhite
SOURCE_TRANSFERS = ("srgb", "rec709", "gamma22", "gamma24")   # rudra/video.py transfer_to_linear's names
SOURCE_PRIMARIES = ("rec709", "rec2020")                       # rudra/video.py LUMA
W2020 = np.array([0.2627, 0.6780, 0.0593], np.float32)   # as tools/step10_flicker.py
BINS = np.linspace(0.0, 4.0, 4001)                        # as tools/step10_flicker.py
BANDS = ("shadows", "midtones", "highlights", "clipped")
CLASSES = ("preserved", "follows", "reconstructed", "estimated", "generated")   # core/composite.hpp PixelClass
REFERRED = ("scene", "display")
DEFAULT_CONFIG = Path(__file__).resolve().parents[2] / "configs" / "qa_hdr_report.json"

# The words a report uses for inferred pixels. Fixed, and held by a test: inferred detail is never "recovered".
WORDS_ESTIMATED = "extrapolated where the SDR held no information"
WORDS_GENERATED = "generated: plausible, not recovered"


# ---------------------------------------------------------------------------------------------------------------------
# configuration


def load_config(path: Path | str | None = None) -> dict[str, Any]:
    """Every key not starting with "_", as its "value" (rudra/qc.py load_thresholds' rule)."""
    p = Path(path) if path else DEFAULT_CONFIG
    raw = json.loads(p.read_text(encoding="utf-8"))
    cfg = {k: v["value"] for k, v in raw.items() if not k.startswith("_")}
    cfg["_reasons"] = {k: f'{v.get("reason", "")} (source: {v.get("source", "unstated")})'
                       for k, v in raw.items() if not k.startswith("_")}
    cfg["_sha256"] = hashlib.sha256(p.read_bytes()).hexdigest()
    return cfg


@dataclass(frozen=True)
class Encoding:
    """What the numbers in a rendered frame mean. No defaults: an unknown encoding is refused, never assumed."""
    primaries: str
    unit_nits: float
    referred: str

    def __post_init__(self):
        if self.primaries not in colorspace.PRIMARIES:
            raise ValueError(f"unknown primaries {self.primaries!r}: one of {sorted(colorspace.PRIMARIES)}; "
                             "the meter does not guess an encoding")
        if not (self.unit_nits > 0 and math.isfinite(self.unit_nits)):
            raise ValueError(f"unit_nits must be a positive number of nits, got {self.unit_nits!r}")
        if self.referred not in REFERRED:
            raise ValueError(f"referred must be one of {REFERRED}, got {self.referred!r}")

    def as_dict(self) -> dict:
        return {"primaries": self.primaries, "unit_nits": self.unit_nits, "referred": self.referred}


# ---------------------------------------------------------------------------------------------------------------------
# small helpers


class _Hist:
    """A 0..4 stop histogram with 0.001-stop bins and its quantiles, exactly as tools/step10_flicker.Meter keeps it."""

    def __init__(self):
        self.hist = np.zeros(len(BINS) - 1, np.int64)
        self.max = 0.0

    def add(self, d: np.ndarray) -> None:
        if d.size:
            self.hist += np.histogram(np.minimum(d, BINS[-1] - 1e-6), BINS)[0]
            self.max = max(self.max, float(d.max()))

    @property
    def n(self) -> int:
        return int(self.hist.sum())

    def quantile(self, q: float) -> float | None:
        n = self.n
        if n == 0:
            return None
        k = int(np.searchsorted(np.cumsum(self.hist), q * n))
        return float(BINS[min(k + 1, len(BINS) - 1)])


def _luminance_2020(rgb: np.ndarray, primaries: str) -> np.ndarray:
    """Rec.2020 luminance, float32. Rec.2020 frames take the Step 10 meter's own arithmetic, bit for bit."""
    x = rgb.astype(np.float32, copy=False)
    if primaries != "rec2020":
        x = colorspace.convert(x, primaries, "rec2020")
    return x @ W2020


def _outside_share(rgb: np.ndarray, m: np.ndarray, judged: np.ndarray, tol: float) -> float:
    """Share of the judged pixels whose smallest component under matrix m is below -tol x the largest |component|."""
    if not judged.any():
        return 0.0
    x = rgb[judged].astype(np.float32) @ m.T.astype(np.float32)
    lo = x.min(axis=1)
    big = np.abs(x).max(axis=1)
    return float(np.count_nonzero(lo < -tol * big)) / float(rgb.shape[0] * rgb.shape[1])


def _source_linear_lut(transfer: str) -> np.ndarray:
    """Linear light of each 8-bit code through the source's transfer, by rudra/video.py's transfer_to_linear on the
    float32 code / 255 that its source_luminance would be handed: the movie export's own decoding, as a table."""
    from .. import video   # torch-free
    codes = (np.arange(256, dtype=np.float32) / np.float32(255.0)).astype(np.float64)
    return video.transfer_to_linear(codes, transfer)


def _blur(img: np.ndarray, sigma: float) -> np.ndarray:
    """cv2.GaussianBlur(img, (0, 0), sigma) on OpenCV's plain (non-SIMD) code path. Its optimized float32 paths differ
    from machine to machine in the last bits (measured 15 Dec 2026, docs/roadmap/RUDRA_M2_QA_PORT_PLAN.md), and the
    report is held byte for byte by the native port's goldens, so the reference pins the plain path (Ahmed, 15 Dec)."""
    import cv2  # the package's own dependency (opencv-python-headless)
    was = cv2.useOptimized()
    cv2.setUseOptimized(False)
    try:
        return cv2.GaussianBlur(img, (0, 0), sigma)
    finally:
        cv2.setUseOptimized(was)


def _dilate(mask: np.ndarray, size: int) -> np.ndarray:
    """cv2.dilate with a size x size square of ones, on OpenCV's plain path like _blur."""
    import cv2  # the package's own dependency (opencv-python-headless)
    was = cv2.useOptimized()
    cv2.setUseOptimized(False)
    try:
        return cv2.dilate(mask, np.ones((size, size), np.uint8))
    finally:
        cv2.setUseOptimized(was)


def _structure(out_log: np.ndarray, x: np.ndarray, keep: np.ndarray, sigma: float, min_pixels: int):
    """Detail and structure of the render against the source, on the kept pixels.

    The render's own tone curve is fitted from the source first: the mean of the render's log2 luminance in 64 bins of
    `x` (the source's log2 luminance, or its luma code), both blurred to four times `sigma`, so the fit sees the
    picture's levels and not its fine detail. A curve, an exposure or a fade then changes nothing here, while a blur
    or added noise in the render can't bend the fit to hide itself. What is left is the fine detail: the high-pass
    (minus a Gaussian blur of `sigma` px) of the render's log2 luminance against that of the source mapped through the
    fitted curve. Returns (detail ratio, correlation, pixels) or None."""
    n = int(np.count_nonzero(keep))
    if n < min_pixels:
        return None
    out = out_log.astype(np.float32)
    xf = x.astype(np.float32)
    xl = _blur(xf, 4 * sigma)[keep].astype(np.float64)
    ol = _blur(out, 4 * sigma)[keep].astype(np.float64)
    lo, hi = float(xl.min()), float(xl.max())
    if hi - lo < 1e-9:
        return None
    nb = 64
    ik = np.clip(((xl - lo) / (hi - lo) * nb).astype(np.int64), 0, nb - 1)
    cnt = np.bincount(ik, minlength=nb)
    sx = np.bincount(ik, weights=xl, minlength=nb)
    sy = np.bincount(ik, weights=ol, minlength=nb)
    ok = cnt >= 16
    if np.count_nonzero(ok) < 2:
        return None
    fx, fy = sx[ok] / cnt[ok], sy[ok] / cnt[ok]
    ref = np.interp(x, fx, fy)
    # fine detail reaches past the blurred levels' range: continue the curve along its end slopes, never flat
    ref = np.where(x < fx[0], fy[0] + (x - fx[0]) * (fy[1] - fy[0]) / (fx[1] - fx[0]), ref)
    ref = np.where(x > fx[-1], fy[-1] + (x - fx[-1]) * (fy[-1] - fy[-2]) / (fx[-1] - fx[-2]), ref)
    ref = ref.astype(np.float32)
    ho = (out - _blur(out, sigma))[keep].astype(np.float64)
    hr = (ref - _blur(ref, sigma))[keep].astype(np.float64)
    er, eo = math.sqrt(float(np.mean(hr * hr))), math.sqrt(float(np.mean(ho * ho)))
    if er <= 0 or eo <= 0:
        return None
    corr = float(np.mean((ho - ho.mean()) * (hr - hr.mean())) / (ho.std() * hr.std()))
    return eo / er, corr, n


def _round(v, sig=6):
    """Six significant digits, so a share of a few pixels in a million does not round to 0."""
    if v is None:
        return None
    if isinstance(v, float):
        return None if not math.isfinite(v) else float(f"{v:.{sig}g}")
    return v


# ---------------------------------------------------------------------------------------------------------------------
# the meter


class QaMeter:
    """Feed frames in order with add(); report() builds the JSON-ready report.

    `cuts`: frame indices (0-based, in the order fed) that start a shot. None: detected on the output with
    rudra.delivery.metadata's histogram distance (detect_shots' rule, applied as each frame arrives).
    """

    def __init__(self, encoding: Encoding, config: dict | None = None, mastering_peak_nits: float | None = None,
                 cuts: list[int] | None = None, source_transfer: str | None = None,
                 source_primaries: str | None = None):
        if (source_transfer is None) != (source_primaries is None):
            raise ValueError("give the source's transfer and primaries together, or neither")
        if source_transfer is not None and source_transfer not in SOURCE_TRANSFERS:
            raise ValueError(f"unknown source transfer {source_transfer!r}: one of {SOURCE_TRANSFERS}")
        if source_primaries is not None and source_primaries not in SOURCE_PRIMARIES:
            raise ValueError(f"unknown source primaries {source_primaries!r}: one of {SOURCE_PRIMARIES}")
        self.enc = encoding
        self.cfg = config if config is not None else load_config()
        self.src_transfer, self.src_primaries = source_transfer, source_primaries
        self._lut = _source_linear_lut(source_transfer) if source_transfer else None
        self._luma = None
        if source_primaries:
            from .. import video   # torch-free
            self._luma = np.array(video.LUMA[source_primaries], np.float64)
        self._luma_codes = np.array((0.2126, 0.7152, 0.0722) if source_primaries != "rec2020"
                                    else (0.2627, 0.6780, 0.0593), np.float32)
        self.rel_exposure: list[tuple[int, float, float]] = []   # (index, global, local) per comparison
        self._prev_cells = None                                 # (source cells, render cells) of the frame before
        self.structure: list[tuple[int, float, float, int]] = []   # (index, detail ratio, correlation, pixels)
        self.peak = mastering_peak_nits
        self.given_cuts = sorted(set(int(c) for c in cuts)) if cuts is not None else None
        self.cuts: list[int] = []
        self.frames: list[dict] = []
        self.stats: list[metadata.FrameStats] = []
        self.size: tuple[int, int] | None = None
        self.size_mismatch: list[int] = []
        self.frame_numbers: list[int | None] = []
        self.bands = {b: _Hist() for b in BANDS}
        self.exposure = _Hist()
        self.has_source = None   # None until the first frame says
        self.source_mismatch: list[int] = []
        self.class_totals = np.zeros(len(CLASSES), np.float64)
        self.class_pixels = 0
        self.conf_sum, self.conf_n = 0.0, 0
        self.recon_sum, self.recon_n = 0.0, 0
        self._prev = None   # (index, codes or None, Y, log_hist), at the temporal analysis width
        self._mats = {g: colorspace.rgb_to_rgb_matrix(encoding.primaries, g).astype(np.float32)
                      for g in ("rec709", "p3d65", "rec2020")}
        self._to_ap0 = colorspace.rgb_to_rgb_matrix(encoding.primaries, "ap0").astype(np.float32)
        self.analysis_size: tuple[int, int] | None = None

    # -- one frame ----------------------------------------------------------------------------------------------------

    def add(self, rgb: np.ndarray, *, frame_number: int | None = None, source_codes: np.ndarray | None = None,
            pixel_class: np.ndarray | None = None, confidence: np.ndarray | None = None,
            reconstructed: np.ndarray | None = None) -> None:
        rgb = np.asarray(rgb)
        if rgb.ndim != 3 or rgb.shape[2] < 3:
            raise ValueError(f"expected (H, W, 3) frames, got {rgb.shape}")
        rgb = rgb[..., :3]
        index = len(self.frames)
        h, w = rgb.shape[:2]
        rec: dict[str, Any] = {"index": index, "frame_number": frame_number}
        self.frame_numbers.append(frame_number)
        if self.size is None:
            self.size = (h, w)
        elif self.size != (h, w):
            self.size_mismatch.append(index)
            rec["size_mismatch"] = [h, w]
            self.frames.append(rec)
            self._prev = None   # nothing to compare across a size change
            self._prev_cells = None
            return

        # invalid values. NaN and Inf in the stored values (rudra/qc.py's rule), and a negative luminance: a sign error,
        # the rule the learned route's own appearance check uses ("no new negative luminance", provenance
        # new_negative_luminance). A negative component in the stored primaries is a colour outside that gamut (ACEScg
        # masters are signed by contract), and a negative AP0 component a colour outside AP0's triangle (ACEScg's own
        # red and green primaries sit just outside it): both are counted, not failed.
        nan = int(np.count_nonzero(np.isnan(rgb)))
        inf = int(np.count_nonzero(np.isinf(rgb)))
        clean = np.nan_to_num(rgb.astype(np.float32, copy=False), nan=0.0, posinf=0.0, neginf=0.0)
        tol = self.cfg["gamut_tolerance"]
        y = _luminance_2020(clean, self.enc.primaries)
        big = np.abs(clean).max(axis=2)
        ap0 = clean @ self._to_ap0.T
        rec["invalid"] = {"nan": nan, "inf": inf,
                          "negative_luminance": int(np.count_nonzero(y < -tol * big)),
                          "negative_stored": int(np.count_nonzero(clean < 0)),
                          "outside_ap0": int(np.count_nonzero(ap0.min(axis=2) < -tol * np.abs(ap0).max(axis=2)))}
        del ap0

        # luminance distribution: the product's own MaxRGB statistics, in nits
        st = metadata.analyze_frame(clean * np.float32(self.enc.unit_nits), index=index)
        self.stats.append(st)
        rec["maxrgb_nits"] = {"min": st.min_nits, "avg": st.avg_nits, "max": st.max_nits,
                              "p99_98": st.percentiles_nits[-1]}

        # clipping: the frame's own plateau above diffuse white, and the share at the delivery peak
        maxrgb = np.maximum(clean, 0.0).max(axis=2)
        fmax = float(maxrgb.max()) if maxrgb.size else 0.0
        if fmax * self.enc.unit_nits > DIFFUSE_WHITE_NITS:
            rec["plateau_share"] = float(np.count_nonzero(maxrgb >= fmax * (1.0 - self.cfg["plateau_rel"]))) / maxrgb.size
        else:
            rec["plateau_share"] = 0.0
        if self.peak:
            rec["at_peak_share"] = float(np.count_nonzero(maxrgb * self.enc.unit_nits >= self.peak)) / maxrgb.size

        # gamut excursions, on pixels brighter than a floor
        floor = self.cfg["gamut_floor_white"] * DIFFUSE_WHITE_NITS / self.enc.unit_nits
        judged = y > floor
        rec["outside_share"] = {g: _outside_share(clean, m, judged, tol) for g, m in self._mats.items()}

        # cuts: given, or detected as each frame arrives (detect_shots' distance and threshold)
        if self.given_cuts is not None:
            cut = index in self.given_cuts or index == 0
        else:
            cut = index == 0
            if self._prev is not None and self._prev[3] is not None and st.log_hist is not None:
                a, b = self._prev[3], st.log_hist
                cut = cut or float(0.5 * np.sum((a - b) ** 2 / (a + b + 1e-9))) > self.cfg["cut_threshold"]
        if cut:
            self.cuts.append(index)
        rec["cut"] = bool(cut)

        # source facts and still-pixel flicker
        codes = None
        if source_codes is not None:
            codes = np.asarray(source_codes)
            if codes.dtype != np.uint8 or codes.shape[:2] != (h, w) or codes.ndim != 3:
                self.source_mismatch.append(index)
                codes = None
            else:
                codes = codes[..., :3]
                top = codes.max(axis=2)
                rec["source_clipped_share"] = float(np.count_nonzero(top >= self.cfg["clip_code"])) / top.size
        if self.has_source is None:
            self.has_source = codes is not None
        elif self.has_source and codes is None:
            self.has_source = False   # one frame without a source spoils the band measure

        # temporal measures at the flicker gate's analysis width: the 0.10-stop limit was set on frames 960 wide
        # (tools/step10_flicker.py --width), so a wider render's light is area-averaged to that width first, and the
        # source codes with it. The gate rebuilt its frames at that width; this is close to it, not identical. Below
        # the clip, "still" means bit-identical at full size: a block is still only when every source pixel in it is,
        # because codes that match after averaging can hide pixels that moved.
        prev = self._prev
        still_other = None
        if codes is not None and prev is not None and prev[4] is not None and not cut:
            move = np.abs(codes.astype(np.int16) - prev[4].astype(np.int16)).max(axis=2)
            still_other = move <= self.cfg["still_codes_other"]
        yt, ct = y, codes
        aw = self.cfg.get("temporal_analysis_width")
        if aw and w > aw:
            import cv2  # the package's own dependency (opencv-python-headless)
            size = (int(aw), int(round(h * aw / w / 2) * 2))
            yt = cv2.resize(y, size, interpolation=cv2.INTER_AREA)
            ct = cv2.resize(codes, size, interpolation=cv2.INTER_AREA) if codes is not None else None
            if still_other is not None:
                still_other = cv2.resize(still_other.astype(np.float32), size, interpolation=cv2.INTER_AREA) >= 1 - 1e-6
            self.analysis_size = (size[1], size[0])
        logy = np.log2(np.maximum(yt, 1e-12))
        pos = yt > 0
        rec["mean_log2_y"] = float(logy[pos].mean()) if pos.any() else None
        if prev is not None and not cut:
            # exposure change: includes legitimate scene change, never gated
            if rec["mean_log2_y"] is not None and self.frames[-1].get("mean_log2_y") is not None:
                dexp = abs(rec["mean_log2_y"] - self.frames[-1]["mean_log2_y"])
                rec["exposure_change"] = dexp
                self.exposure.add(np.array([dexp]))
            if ct is not None and prev[1] is not None and still_other is not None:
                self._bands(ct, prev[1], yt, prev[2], still_other)
        self._prev = (index, ct, yt, st.log_hist, codes)

        # M4: the movie export's own flicker measure (rudra/video.py, video/src/convert.cpp): how far the render's
        # exposure moved beyond the source's, on the 36 x 64 area thumbnail of each luminance (1.0 = diffuse white),
        # globally and cell by cell. Needs the source and its transfer; never compared across a cut.
        cells = None
        if codes is not None and self._lut is not None:
            from .. import video   # torch-free
            y_src = self._lut[codes] @ self._luma
            cells = (video.exposure_cells(y_src),
                     video.exposure_cells(y.astype(np.float64) * (self.enc.unit_nits / DIFFUSE_WHITE_NITS)))
            pc = self._prev_cells
            if pc is not None and not cut:
                g = abs((float(np.mean(cells[1])) - float(np.mean(pc[1]))) -
                        (float(np.mean(cells[0])) - float(np.mean(pc[0]))))
                loc = float(np.mean(np.abs((cells[1] - pc[1]) - (cells[0] - pc[0]))))
                rec["relative_exposure_flicker"] = g
                rec["relative_exposure_flicker_local"] = loc
                self.rel_exposure.append((index, g, loc))
        self._prev_cells = cells

        # M4: structure and detail against the source, at full size, where the source holds texture it neither clips
        # nor crushes (and away from such areas by three blur radii, so the reconstruction there does not leak in)
        if codes is not None:
            self._structure_frame(rec, index, codes, y)

        # provenance: pixel classes, confidence, the learned route's mask
        if pixel_class is not None:
            cls = np.asarray(pixel_class)
            if cls.shape != (h, w):
                raise ValueError(f"pixel_class must be (H, W), got {cls.shape}")
            counts = np.bincount(np.clip(cls.astype(np.int64).ravel(), 0, len(CLASSES) - 1), minlength=len(CLASSES))
            rec["class_share"] = {c: float(counts[i]) / cls.size for i, c in enumerate(CLASSES)}
            self.class_totals += counts
            self.class_pixels += cls.size
        if confidence is not None:
            conf = np.asarray(confidence, np.float64)
            changed = (np.asarray(pixel_class) >= 2) if pixel_class is not None else conf < 1.0
            if changed.any():
                self.conf_sum += float(conf[changed].sum())
                self.conf_n += int(np.count_nonzero(changed))
        if reconstructed is not None:
            r = np.asarray(reconstructed)
            share = float(np.count_nonzero(r > 0)) / r.size
            rec["reconstructed_share"] = share
            self.recon_sum += share
            self.recon_n += 1
        self.frames.append(rec)

    def _structure_frame(self, rec, index, codes, y) -> None:
        cfg = self.cfg
        s = float(cfg["structure_sigma_px"])
        lo_code, hi_code = cfg["structure_code_range"]
        top = codes.max(axis=2)
        eligible = (top >= lo_code) & (top <= hi_code) & (y > 0)
        r = int(math.ceil(3 * s))
        near = _dilate((~eligible).astype(np.uint8), 2 * r + 1) > 0
        luma = codes.astype(np.float32) @ self._luma_codes
        m1 = _blur(luma, s)
        m2 = _blur(luma * luma, s)
        textured = np.sqrt(np.maximum(m2 - m1 * m1, 0.0)) >= cfg["structure_texture_min_codes"]
        keep = eligible & ~near & textured
        if self._lut is not None:
            x = np.log2(np.maximum(self._lut[codes] @ self._luma, 1e-12))
        else:
            x = luma.astype(np.float64)
        res = _structure(np.log2(np.maximum(y, 1e-12)), x, keep, s, int(cfg["structure_min_pixels"]))
        rec["structure_pixels"] = int(np.count_nonzero(keep))
        if res is not None:
            ratio, corr, n = res
            rec["detail_ratio"], rec["structure_correlation"] = ratio, corr
            self.structure.append((index, ratio, corr, n))

    def _bands(self, codes, pcodes, y, py, still_other) -> None:
        """Codes, luminance and `still_other` at the analysis size. The clipped band is the Step 10 gate's meter on
        these codes (every channel within 2 codes); the others take `still_other` (bit-identical at full size)."""
        top = codes.max(axis=2)
        move = np.abs(codes.astype(np.int16) - pcodes.astype(np.int16)).max(axis=2)
        both = (y > 0) & (py > 0)
        lo = self.cfg["band_lower_codes"]
        edges = [("shadows", lo["shadows"], lo["midtones"]), ("midtones", lo["midtones"], lo["highlights"]),
                 ("highlights", lo["highlights"], lo["clipped"]), ("clipped", lo["clipped"], 256)]
        for band, a, b in edges:
            still = (move <= self.cfg["still_codes_clipped"]) if band == "clipped" else still_other
            m = (top >= a) & (top < b) & still & both
            if m.any():
                self.bands[band].add(np.abs(np.log2(y[m]) - np.log2(py[m])))

    # -- the report ---------------------------------------------------------------------------------------------------

    def report(self, declared: dict | None = None, render_info: dict | None = None) -> dict:
        cfg = self.cfg
        n = len(self.frames)
        checks: list[dict] = []
        not_measured: list[dict] = []

        def check(cid, section, value, limit, verdict, key=None):
            checks.append({"id": cid, "section": section, "value": _round(value), "limit": limit,
                           "verdict": verdict, "reason": cfg["_reasons"].get(key or "", "")})

        # integrity
        numbers = [f for f in self.frame_numbers if f is not None]
        missing: list[int] = []
        if numbers:
            have = set(numbers)
            missing = [k for k in range(min(numbers), max(numbers) + 1) if k not in have]
        integrity = {"frames": n, "missing_frames": missing[:1000], "missing_count": len(missing),
                     "size_mismatch_frames": self.size_mismatch, "numbered": bool(numbers)}
        check("integrity.missing_frames", "measured", len(missing), 0, "FAIL" if missing else "PASS")
        check("integrity.size_mismatch", "measured", len(self.size_mismatch), 0,
              "FAIL" if self.size_mismatch else "PASS")

        # invalid values
        valid = [f for f in self.frames if "invalid" in f]
        inv = {k: int(sum(f["invalid"][k] for f in valid))
               for k in ("nan", "inf", "negative_luminance", "negative_stored", "outside_ap0")}
        inv_frames = {k: [f["index"] for f in valid if f["invalid"][k]][:100] for k in inv}
        for k, key in (("nan", "nan_max"), ("inf", "inf_max"), ("negative_luminance", "negative_max")):
            check(f"invalid.{k}", "measured", inv[k], cfg[key], "FAIL" if inv[k] > cfg[key] else "PASS", key)

        # luminance
        luminance: dict[str, Any] = {"referred": self.enc.referred}
        if self.stats:
            maxcll, maxfall = metadata.maxcll_maxfall(self.stats)
            p9998 = max(s.percentiles_nits[-1] for s in self.stats)
            luminance.update({"maxcll": maxcll, "maxfall": maxfall, "max_p99_98_nits": p9998,
                              "peak_frame": int(max(self.stats, key=lambda s: s.max_nits).index)})
            ratio = maxcll / max(p9998, DIFFUSE_WHITE_NITS)
            luminance["speck_ratio"] = ratio
            speck = ratio > cfg["speck_ratio"] and maxcll > cfg["speck_min_nits"]
            check("luminance.maxcll_speck", "measured", ratio, cfg["speck_ratio"], "REVIEW" if speck else "PASS",
                  "speck_ratio")

        # clipping
        plateau = [f.get("plateau_share", 0.0) for f in valid]
        clipping = {"plateau_share_max": max(plateau) if plateau else None,
                    "plateau_frames_over_limit": [f["index"] for f in valid
                                                  if f.get("plateau_share", 0) * 100 > cfg["plateau_review_pct"]][:100]}
        if self.peak:
            clipping["at_peak_share_max"] = max((f.get("at_peak_share", 0.0) for f in valid), default=None)
            clipping["mastering_peak_nits"] = self.peak
        worst_plateau = (max(plateau) if plateau else 0.0) * 100
        check("clipping.plateau", "measured", worst_plateau, cfg["plateau_review_pct"],
              "REVIEW" if worst_plateau > cfg["plateau_review_pct"] else "PASS", "plateau_review_pct")

        # gamut
        gamut = {}
        for g in ("rec709", "p3d65", "rec2020"):
            shares = [f["outside_share"][g] for f in valid]
            gamut[f"outside_{g}_max_pct"] = max(shares) * 100 if shares else None
            gamut[f"outside_{g}_mean_pct"] = float(np.mean(shares)) * 100 if shares else None
        worst_p3 = gamut.get("outside_p3d65_max_pct") or 0.0
        check("gamut.outside_p3d65", "measured", worst_p3, cfg["outside_p3d65_review_pct"],
              "REVIEW" if worst_p3 > cfg["outside_p3d65_review_pct"] else "PASS", "outside_p3d65_review_pct")

        # temporal
        temporal: dict[str, Any] = {
            "analysis_size": list(self.analysis_size) if self.analysis_size else [h0 for h0 in (self.size or ())],
            "analysis_note": ("light area-averaged to the flicker gate's width before the temporal measures"
                              if self.analysis_size else "at the render's own size"),
            "cuts": {"from": "given" if self.given_cuts is not None else "detected", "frames": self.cuts},
            "exposure_change": {"p95": self.exposure.quantile(0.95), "max": self.exposure.max if self.exposure.n else None,
                                "comparisons": self.exposure.n,
                                "note": "output only; includes legitimate scene change, so it is not gated"},
            "still_pixel_flicker": {},
        }
        limit = cfg["flicker_still_p95_max_stops"]
        for band in BANDS:
            hb = self.bands[band]
            temporal["still_pixel_flicker"][band] = {"p50": hb.quantile(0.5), "p95": hb.quantile(0.95),
                                                     "max": hb.max if hb.n else None, "pixels": hb.n}
            cid = f"temporal.still_p95.{band}"
            if not self.has_source:
                why = "no source frames (or not one for every frame)" if not self.source_mismatch else \
                      f"source frames do not match the render ({len(self.source_mismatch)} frames)"
                check(cid, "measured", None, limit, "NOT_MEASURED", "flicker_still_p95_max_stops")
                not_measured.append({"what": cid, "kind": "missing_input", "why": why})
            elif hb.n < cfg["temporal_min_pixels"]:
                check(cid, "measured", hb.quantile(0.95), limit, "NOT_MEASURED", "temporal_min_pixels")
                not_measured.append({"what": cid, "kind": "too_few_pixels",
                                     "why": f"{hb.n} still-pixel comparisons, under {cfg['temporal_min_pixels']}"})
            else:
                p95 = hb.quantile(0.95)
                check(cid, "measured", p95, limit, "FAIL" if p95 > limit else "PASS", "flicker_still_p95_max_stops")
        # M4: exposure flicker relative to the source (REVIEW only: provisional until registered with B0's numbers)
        cid, key = "temporal.source_relative_exposure", "relative_exposure_p95_review_stops"
        rel = {"basis": "rudra/video.py exposure_cells: log2 of a 36 x 64 area thumbnail, 1.0 = diffuse white",
               "source_transfer": self.src_transfer, "source_primaries": self.src_primaries,
               "comparisons": len(self.rel_exposure)}
        if not self.has_source or self._lut is None:
            why = ("no source frames" if not self.has_source else
                   "the source's transfer and primaries were not given (the meter does not assume them)")
            check(cid, "measured", None, cfg[key], "NOT_MEASURED", key)
            not_measured.append({"what": cid, "kind": "missing_input", "why": why})
        elif not self.rel_exposure:
            check(cid, "measured", None, cfg[key], "NOT_MEASURED", key)
            not_measured.append({"what": cid, "kind": "too_few_pixels", "why": "no two frames of one shot to compare"})
        else:
            g = np.array([e[1] for e in self.rel_exposure])
            loc = np.array([e[2] for e in self.rel_exposure])
            rel.update({"p95": float(np.percentile(g, 95)), "max": float(g.max()), "mean": float(g.mean()),
                        "max_frame": int(self.rel_exposure[int(g.argmax())][0]),
                        "local_p95": float(np.percentile(loc, 95)), "local_max": float(loc.max())})
            check(cid, "measured", rel["p95"], cfg[key], "REVIEW" if rel["p95"] > cfg[key] else "PASS", key)
        temporal["source_relative_exposure"] = rel

        # metadata: checked only when declared and comparable; otherwise there is nothing to check, which is not a gap
        meta: dict[str, Any] = {}
        decl = declared or {}
        for key in ("maxcll", "maxfall"):
            cid = f"metadata.{key}"
            if decl.get(key) is None or not self.stats:
                continue
            if decl.get("referred", self.enc.referred) != self.enc.referred:
                meta[key] = {"declared": decl[key], "measured": luminance[key], "comparable": False,
                             "why": f"declared {decl.get('referred')}-referred, render {self.enc.referred}-referred"}
                continue
            m = luminance[key]
            tol = max(cfg["metadata_tol_nits"], cfg["metadata_tol_rel"] * max(abs(m), abs(decl[key])))
            diff = abs(float(decl[key]) - float(m))
            meta[key] = {"declared": decl[key], "measured": m, "difference": diff, "tolerance": tol, "comparable": True}
            check(cid, "measured", diff, tol, "FAIL" if diff > tol else "PASS", "metadata_tol_rel")

        # provenance: estimated and inferred
        estimated: dict[str, Any] = {"note": "rudra.confidence is a constraint score (how tightly the SDR pins the "
                                             "value), not a calibrated probability"}
        inferred: dict[str, Any] = {"wording": {"estimated": WORDS_ESTIMATED, "generated": WORDS_GENERATED}}
        if self.class_pixels:
            share = {c: float(self.class_totals[i] / self.class_pixels) for i, c in enumerate(CLASSES)}
            inferred.update({"class_share": share, "estimated_share": share["estimated"],
                             "generated_share": share["generated"],
                             "share": share["estimated"] + share["generated"]})
        else:
            not_measured.append({"what": "inferred.class_share", "kind": "missing_input",
                                 "why": "no pixel class plane (rudra.class)"})
        if self.conf_n:
            estimated["mean_confidence_changed"] = self.conf_sum / self.conf_n
            estimated["changed_pixels"] = self.conf_n
        else:
            not_measured.append({"what": "estimated.mean_confidence_changed", "kind": "missing_input",
                                 "why": "no confidence plane (rudra.confidence)"})
        if self.recon_n:
            inferred["reconstructed_mask_share_mean"] = self.recon_sum / self.recon_n
        # M4: structure and detail against the source (REVIEW only: provisional until registered with B0's numbers)
        structure: dict[str, Any] = {
            "basis": ("the source's log2 luminance through its transfer" if self._lut is not None
                      else "the source's luma code, an approximation (no transfer given: the curve's bend and colour "
                           "detail move the ratio by up to about 0.1)"),
            "sigma_px": cfg["structure_sigma_px"], "frames_measured": len(self.structure),
            "note": "the render's own tone curve is fitted from the source first, so a curve, an exposure or a fade "
                    "changes nothing here; a ratio under 1 is detail lost (or noise cleaned), over 1 detail added"}
        sids = ("structure.detail_lost", "structure.detail_added", "structure.correlation")
        if not self.structure:
            why = ("no source frames" if not self.has_source else
                   f"no frame had {cfg['structure_min_pixels']} textured pixels the source neither clips nor crushes")
            for sid in sids:
                check(sid, "measured", None, None, "NOT_MEASURED")
            not_measured.append({"what": "structure", "kind": "missing_input" if not self.has_source
                                 else "too_few_pixels", "why": why})
        else:
            ratios = np.array([s[1] for s in self.structure])
            corrs = np.array([s[2] for s in self.structure])
            structure.update({
                "detail_ratio": {"min": float(ratios.min()), "median": float(np.median(ratios)),
                                 "max": float(ratios.max()), "min_frame": int(self.structure[int(ratios.argmin())][0])},
                "correlation": {"min": float(corrs.min()), "median": float(np.median(corrs)),
                                "min_frame": int(self.structure[int(corrs.argmin())][0])},
                "pixels_mean": float(np.mean([s[3] for s in self.structure]))})
            lo_r, hi_r, lo_c = cfg["detail_ratio_review_min"], cfg["detail_ratio_review_max"], \
                cfg["correlation_review_min"]
            check(sids[0], "measured", float(ratios.min()), lo_r, "REVIEW" if ratios.min() < lo_r else "PASS",
                  "detail_ratio_review_min")
            check(sids[1], "measured", float(ratios.max()), hi_r, "REVIEW" if ratios.max() > hi_r else "PASS",
                  "detail_ratio_review_max")
            check(sids[2], "measured", float(corrs.min()), lo_c, "REVIEW" if corrs.min() < lo_c else "PASS",
                  "correlation_review_min")
        not_measured.append({"what": "motion_consistency", "kind": "not_in_v1",
                             "why": "needs the motion module; planned with the temporal engine"})

        source: dict[str, Any] = {"present": bool(self.has_source)}
        if self.has_source:
            shares = [f["source_clipped_share"] for f in self.frames if "source_clipped_share" in f]
            source["clipped_share_mean"] = float(np.mean(shares)) if shares else None
            source["clip_code"] = cfg["clip_code"]
        if self.source_mismatch:
            source["mismatched_frames"] = self.source_mismatch[:100]

        verdicts = [c["verdict"] for c in checks]
        verdict = "FAIL" if "FAIL" in verdicts else "REVIEW" if "REVIEW" in verdicts else "PASS"
        h, w = self.size or (0, 0)
        render = {"frames": n, "width": w, "height": h, "encoding": self.enc.as_dict()}
        if render_info:
            render.update(render_info)
        try:
            from .. import __version__ as rudra_version
        except Exception:  # pragma: no cover
            rudra_version = None
        return _clean({
            "schema": SCHEMA, "version": VERSION,
            "tool": {"name": "rudra.qa.hdr_qa", "rudra_version": rudra_version, "config_sha256": cfg["_sha256"]},
            "render": render,
            "source": source,
            "measured": {"integrity": integrity, "invalid": {"totals": inv, "frames": inv_frames},
                         "luminance": luminance, "clipping": clipping, "gamut": gamut, "temporal": temporal,
                         "structure": structure, "metadata": meta},
            "estimated": estimated,
            "inferred": inferred,
            "checks": checks,
            "not_measured": not_measured,
            "verdict": verdict,
            "complete": not any(c["verdict"] == "NOT_MEASURED" for c in checks),
            "frames": [{k: v for k, v in f.items() if k != "mean_log2_y"} for f in self.frames],
        })


def _clean(x):
    """JSON-safe: numpy scalars to Python, non-finite floats to None, floats rounded to 6 places."""
    if isinstance(x, dict):
        return {k: _clean(v) for k, v in x.items()}
    if isinstance(x, (list, tuple)):
        return [_clean(v) for v in x]
    if isinstance(x, (np.integer,)):
        return int(x)
    if isinstance(x, (float, np.floating)):
        return _round(float(x))
    if isinstance(x, np.bool_):
        return bool(x)
    return x


# ---------------------------------------------------------------------------------------------------------------------
# the human-readable report


def _fmt(v, nd=3, unit=""):
    if v is None:
        return "–"
    if isinstance(v, float):
        return f"{v:.{nd}f}{unit}"
    return f"{v}{unit}"


def format_markdown(r: dict, name: str = "render") -> str:
    m, est, inf = r["measured"], r["estimated"], r["inferred"]
    out = [f"# HDR QA report: {name}", ""]
    out.append(f"**Verdict: {r['verdict']}**" + ("" if r["complete"] else " (incomplete: some checks were not measured)"))
    enc = r["render"]["encoding"]
    out.append(f"{r['render']['frames']} frames, {r['render']['width']} × {r['render']['height']}, "
               f"{enc['primaries']}, 1.0 = {enc['unit_nits']:g} nits, {enc['referred']}-referred. "
               f"Schema {r['schema']} v{r['version']}, config {r['tool']['config_sha256'][:12]}.")
    out.append("")
    if r["not_measured"]:
        kinds = {"missing_input": "input not given", "too_few_pixels": "too few pixels",
                 "not_in_v1": "not in this version"}
        out += ["## Not measured", ""]
        out += [f"- `{x['what']}` ({kinds.get(x.get('kind'), x.get('kind'))}): {x['why']}" for x in r["not_measured"]]
        out.append("")
    out += ["## Checks", "", "| Check | Value | Limit | Verdict |", "|---|---|---|---|"]
    out += [f"| `{c['id']}` | {_fmt(c['value'], 4)} | {_fmt(c['limit'], 4)} | {c['verdict']} |" for c in r["checks"]]
    out.append("")
    out += ["## Source (what the input says)", ""]
    s = r["source"]
    if s.get("present"):
        out.append(f"- Source frames given. Mean share at code ≥ {s.get('clip_code')}: "
                   f"{_fmt((s.get('clipped_share_mean') or 0) * 100, 3, ' %')}.")
    else:
        out.append("- No source frames: still-pixel flicker could not be measured.")
    cuts = m["temporal"]["cuts"]
    out.append(f"- Shots start at frames {cuts['frames']} ({cuts['from']}).")
    out.append("")
    out += ["## Measured (the rendered pixels)", ""]
    lum = m["luminance"]
    out.append(f"- MaxCLL {lum.get('maxcll')} nits, MaxFALL {lum.get('maxfall')} nits ({lum.get('referred')}-referred; "
               f"for a scene-referred master these are scene values, not display metadata). Brightest frame "
               f"{lum.get('peak_frame')}; speck ratio {_fmt(lum.get('speck_ratio'), 2)}.")
    inv = m["invalid"]["totals"]
    out.append(f"- Invalid values: {inv['nan']} NaN, {inv['inf']} Inf, {inv['negative_luminance']} negative luminance. "
               f"Counted, not failed: {inv['negative_stored']} negative components in the stored primaries (colours "
               f"outside that gamut) and {inv['outside_ap0']} pixels outside AP0's triangle.")
    ig = m["integrity"]
    out.append(f"- Frames: {ig['frames']}; missing numbers: {ig['missing_count']}; size changes: "
               f"{len(ig['size_mismatch_frames'])}.")
    g = m["gamut"]
    out.append(f"- Outside P3-D65: worst frame {_fmt(g.get('outside_p3d65_max_pct'), 3, ' %')}, mean "
               f"{_fmt(g.get('outside_p3d65_mean_pct'), 3, ' %')}; outside Rec.2020: worst "
               f"{_fmt(g.get('outside_rec2020_max_pct'), 3, ' %')}; outside Rec.709: worst "
               f"{_fmt(g.get('outside_rec709_max_pct'), 3, ' %')}.")
    c = m["clipping"]
    out.append(f"- Plateau at the frame's own maximum: worst {_fmt((c.get('plateau_share_max') or 0) * 100, 4, ' %')}"
               + (f"; at the {c['mastering_peak_nits']:g}-nit delivery peak: worst "
                  f"{_fmt((c.get('at_peak_share_max') or 0) * 100, 3, ' %')}" if "mastering_peak_nits" in c else "")
               + ".")
    t = m["temporal"]
    ex = t["exposure_change"]
    out.append(f"- Temporal measures at {' × '.join(str(v) for v in reversed(t['analysis_size']))} "
               f"({t['analysis_note']}).")
    out.append(f"- Exposure change between frames (output only, includes real scene change): p95 "
               f"{_fmt(ex['p95'], 3, ' stop')}, max {_fmt(ex['max'], 3, ' stop')}.")
    out += ["", "| Band (source code) | Still-pixel comparisons | p50 | p95 | max |", "|---|---|---|---|---|"]
    for band, v in t["still_pixel_flicker"].items():
        out.append(f"| {band} | {v['pixels']} | {_fmt(v['p50'])} | {_fmt(v['p95'])} | {_fmt(v['max'])} |")
    rel = t.get("source_relative_exposure", {})
    out.append("")
    if rel.get("p95") is not None:
        out.append(f"- Exposure flicker beyond the source's own change (the movie export's measure, source read as "
                   f"{rel['source_transfer']} / {rel['source_primaries']}): p95 {_fmt(rel['p95'], 3, ' stop')}, max "
                   f"{_fmt(rel['max'], 3, ' stop')} (frame {rel['max_frame']}); cell by cell p95 "
                   f"{_fmt(rel['local_p95'], 3, ' stop')}, over {rel['comparisons']} comparisons.")
    else:
        out.append("- Exposure flicker beyond the source's own change: not measured (see above).")
    st = m.get("structure", {})
    if st.get("detail_ratio"):
        dr, cr = st["detail_ratio"], st["correlation"]
        out.append(f"- Detail against the source ({st['basis']}; 1.0 = the source's own): median "
                   f"{_fmt(dr['median'])}, worst frame {_fmt(dr['min'])} (frame {dr['min_frame']}), most "
                   f"{_fmt(dr['max'])}. Structure correlation: median {_fmt(cr['median'])}, worst {_fmt(cr['min'])} "
                   f"(frame {cr['min_frame']}). {st['frames_measured']} frames, about {st['pixels_mean']:.0f} "
                   f"textured pixels each.")
    else:
        out.append("- Detail and structure against the source: not measured (see above).")
    if m["metadata"]:
        out += ["", "Metadata:"]
        for k, v in m["metadata"].items():
            if v.get("comparable"):
                out.append(f"- {k}: declared {v['declared']}, measured {v['measured']} (difference "
                           f"{_fmt(v['difference'], 2)}, tolerance {_fmt(v['tolerance'], 2)}).")
            else:
                out.append(f"- {k}: declared {v['declared']}, measured {v['measured']}: not comparable ({v['why']}).")
    out += ["", "## Estimated (RUDRA's constraint scores)", ""]
    out.append(f"- {est['note']}.")
    if "mean_confidence_changed" in est:
        out.append(f"- Mean confidence over changed pixels: {_fmt(est['mean_confidence_changed'])} "
                   f"({est['changed_pixels']} pixels).")
    out += ["", "## Inferred (not read from the source)", ""]
    if "class_share" in inf:
        cs = inf["class_share"]
        out.append(f"- Estimated, {WORDS_ESTIMATED}: {_fmt(cs['estimated'] * 100, 3, ' %')} of pixels.")
        out.append(f"- {WORDS_GENERATED[0].upper() + WORDS_GENERATED[1:]}: {_fmt(cs['generated'] * 100, 3, ' %')}.")
        out.append(f"- Reconstructed where the SDR still had detail: {_fmt(cs['reconstructed'] * 100, 3, ' %')}; "
                   f"unchanged or within 0.1 stop: {_fmt((cs['preserved'] + cs['follows']) * 100, 3, ' %')}.")
    else:
        out.append("- No pixel class plane was given, so the inferred share is not known.")
    if "reconstructed_mask_share_mean" in inf:
        out.append(f"- Learned route's reconstruction mask (`rudra.reconstructed` > 0): "
                   f"{_fmt(inf['reconstructed_mask_share_mean'] * 100, 3, ' %')} of pixels on average.")
    out.append("")
    return "\n".join(out)


# ---------------------------------------------------------------------------------------------------------------------
# command line


_NUM = re.compile(r"(\d+)(?=\D*$)")


def frame_number_of(path: Path) -> int | None:
    m = _NUM.search(path.stem)
    return int(m.group(1)) if m else None


def _read_source(path: Path) -> np.ndarray | None:
    import cv2  # the package's own dependency (opencv-python-headless)
    img = cv2.imread(str(path), cv2.IMREAD_UNCHANGED)
    if img is None or img.dtype != np.uint8 or img.ndim != 3:
        return None
    return np.ascontiguousarray(img[..., 2::-1][..., :3])   # BGR(A) to RGB


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("render", type=Path, help="folder of EXR frames (uncompressed, ZIPS or ZIP)")
    ap.add_argument("--pattern", default="*.exr")
    ap.add_argument("--primaries", required=True, choices=sorted(colorspace.PRIMARIES))
    ap.add_argument("--unit-nits", type=float, required=True, help="nits that 1.0 stands for (RUDRA masters: 203)")
    ap.add_argument("--referred", required=True, choices=REFERRED)
    ap.add_argument("--source-dir", type=Path, help="the source's 8-bit frames, one per render frame, same size")
    ap.add_argument("--source-pattern", default="*.png")
    ap.add_argument("--source-transfer", choices=SOURCE_TRANSFERS,
                    help="how the source's codes become light (gamma24: BT.1886); with --source-primaries")
    ap.add_argument("--source-primaries", choices=SOURCE_PRIMARIES)
    ap.add_argument("--declared-maxcll", type=float)
    ap.add_argument("--declared-maxfall", type=float)
    ap.add_argument("--declared-referred", choices=REFERRED)
    ap.add_argument("--peak-nits", type=float, help="the delivery's mastering peak")
    ap.add_argument("--cuts", help="comma-separated frame indices (0-based) that start a shot")
    ap.add_argument("--first", type=int, default=0, help="first frame (index into the sorted files)")
    ap.add_argument("--count", type=int, help="number of consecutive frames to read")
    ap.add_argument("--config", type=Path)
    ap.add_argument("--out", type=Path, help="folder for qa_report.json and qa_report.md (default: beside the render)")
    a = ap.parse_args(argv)

    from ..delivery.exr import read_exr

    files = sorted(a.render.glob(a.pattern))
    if not files:
        print(f"no frames matching {a.pattern} in {a.render}", file=sys.stderr)
        return 2
    end = len(files) if a.count is None else min(len(files), a.first + a.count)
    files = files[a.first:end]
    sources = None
    if a.source_dir:
        all_src = sorted(a.source_dir.glob(a.source_pattern))
        sources = all_src[a.first:end]
        if len(sources) != len(files):
            print(f"{len(sources)} source frames for {len(files)} render frames: the source is not used",
                  file=sys.stderr)
            sources = None
    if (a.source_transfer is None) != (a.source_primaries is None):
        print("give --source-transfer and --source-primaries together", file=sys.stderr)
        return 2
    meter = QaMeter(Encoding(a.primaries, a.unit_nits, a.referred), load_config(a.config), a.peak_nits,
                    [int(c) for c in a.cuts.split(",")] if a.cuts else None, a.source_transfer, a.source_primaries)
    for i, f in enumerate(files):
        img, attrs = read_exr(f)
        src = _read_source(sources[i]) if sources else None
        meter.add(img, frame_number=frame_number_of(f), source_codes=src,
                  reconstructed=attrs.get("reconstruction_mask"))
    declared = {"maxcll": a.declared_maxcll, "maxfall": a.declared_maxfall,
                "referred": a.declared_referred or a.referred}
    report = meter.report(declared, {"path": str(a.render), "first_file": files[0].name, "last_file": files[-1].name})
    out = a.out or a.render
    out.mkdir(parents=True, exist_ok=True)
    jp, mp = out / "qa_report.json", out / "qa_report.md"
    for p in (jp, mp):
        if p.exists():
            print(f"{p} exists; a report is never overwritten (choose --out)", file=sys.stderr)
            return 2
    jp.write_text(json.dumps(report, indent=1) + "\n", encoding="utf-8")
    mp.write_text(format_markdown(report, a.render.name), encoding="utf-8")
    print(f"{report['verdict']}{'' if report['complete'] else ' (incomplete)'}: {jp}")
    return 0 if report["verdict"] != "FAIL" else 1


if __name__ == "__main__":
    sys.exit(main())
