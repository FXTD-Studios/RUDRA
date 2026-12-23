"""Input analysis (2.0 milestone A1, docs/roadmap/RUDRA_2_0_ARCHITECTURE.md section A): what a shot is, and what RUDRA
will have to infer, before anything is processed.

One report per shot, in four parts:

    source          what the file says about itself: size, frames, rate, bit depth and its colour identity, each part
                    with how it is known (tagged, given by the user, or unknown). Nothing is assumed: where a tag is
                    missing the report says so, and names what the 1.5 app would assume in its place.
    measured        cuts (the product's own detector, found once), noise per luminance band, motion between frames
                    (global speed, the share that moves on its own, the share that holds still), clipping and the
                    distribution of levels
    to_be_inferred  how much of the picture RUDRA will have to extrapolate: fully clipped regions the clip fill
                    rebuilds, and crushed blacks
    not_measured    what this reference leaves to the native tools, with the reason

It is a reference: it changes no setting, no default and no render. The temporal engine (T1 to T3) takes its cuts and
noise; Deliver's confirmation of an unknown colour identity (C1) takes its `how_known`.

    python -m rudra.qa.input_analysis INPUT [--samples 12] [--transfer T --primaries P] [--out DIR]

INPUT is a movie (read with ffprobe and ffmpeg, as the app decodes it) or a folder of 8-bit frames. numpy, OpenCV and
the torch-free delivery layer only.
"""
from __future__ import annotations

import argparse
import json
import math
import re
import subprocess
import sys
from pathlib import Path
from typing import Any

import numpy as np

SCHEMA = "rudra.input_analysis"
VERSION = 1

# ffprobe's colour tags, read as RUDRA reads them (media/src/video_probe.cpp open_video_source_sdr's known lists).
TRANSFER_OF_TAG = {"bt709": "rec709", "iec61966-2-1": "srgb", "gamma22": "gamma22", "smpte2084": "pq",
                   "arib-std-b67": "hlg"}
PRIMARIES_OF_TAG = {"bt709": "rec709", "bt2020": "rec2020"}
HDR_TRANSFERS = ("pq", "hlg")
TRANSFERS = ("srgb", "rec709", "gamma22", "gamma24")   # what a user may give (rudra/video.py transfer_to_linear)
PRIMARIES = ("rec709", "rec2020")
APP_1_5_ASSUMES = {"transfer": "rec709", "primaries": "rec709"}   # open_video_source_sdr, for an untagged movie

CUT_THRESHOLD = 0.15             # video/convert.hpp detect_cuts and rudra/video.py ShadowSmoother: the product's own
MOTION_WIDTH = 480               # global and local motion are measured on the luma at this width
STATIC_CODES = 1                 # a pixel holds still when no channel moved more than this (at full size)
CLIP_CODE = 250                  # rudra/genfill/masks.py tau_high, auto_settings clip_shape
CLIP_SHAPE_WIDTH = 960           # auto_settings clip_shape and highlight_end measure at this width
CORE_MIN_SHARE = 5e-5            # core/fill_region.hpp kAiFillMinCoreShare: a fully clipped area that counts
CRUSHED_CODE = 16                # shadows at or under this code are crushed
NOISE_BANDS = {"shadows": (1, 64), "midtones": (64, 192), "highlights": (192, 250)}
NOISE_MIN_PIXELS = 2000


# ---------------------------------------------------------------------------------------------------------------------
# colour identity


def colour_identity(stream: dict | None, transfer: str | None = None, primaries: str | None = None) -> dict:
    """The colour identity from ffprobe's stream entry, or from what the user gave. Each part says how it is known."""
    s = stream or {}
    out: dict[str, Any] = {}
    for key, tag_key, table, given, choices in (("transfer", "color_transfer", TRANSFER_OF_TAG, transfer, TRANSFERS),
                                                ("primaries", "color_primaries", PRIMARIES_OF_TAG, primaries,
                                                 PRIMARIES)):
        tag = s.get(tag_key)
        if given is not None:
            if given not in choices:
                raise ValueError(f"unknown {key} {given!r}: one of {choices}")
            out[key] = {"value": given, "how_known": "user", "tag": tag}
        elif tag in table:
            out[key] = {"value": table[tag], "how_known": "tagged", "tag": tag}
        else:
            out[key] = {"value": None, "how_known": "unknown", "tag": tag,
                        "app_1_5_assumes": APP_1_5_ASSUMES[key]}
    cs, cr, pix = s.get("color_space"), s.get("color_range"), s.get("pix_fmt", "")
    rgb = pix.startswith(("rgb", "bgr", "gbr", "argb", "abgr", "gray")) or cs == "gbr"
    if rgb:
        out["matrix"] = {"value": "rgb", "how_known": "tagged" if cs else "format", "tag": cs}
    elif cs:
        out["matrix"] = {"value": cs, "how_known": "tagged", "tag": cs}
    else:
        h, w = int(s.get("height") or 0), int(s.get("width") or 0)
        out["matrix"] = {"value": None, "how_known": "unknown", "tag": None,
                         "app_1_5_assumes": "bt709" if h >= 720 or w > 1024 else "bt601"}   # sequence.cpp
    if cr in ("tv", "pc"):
        out["range"] = {"value": "limited" if cr == "tv" else "full", "how_known": "tagged", "tag": cr}
    elif rgb or pix.startswith("yuvj"):
        out["range"] = {"value": "full", "how_known": "format", "tag": cr}
    else:
        out["range"] = {"value": None, "how_known": "unknown", "tag": cr, "app_1_5_assumes": "limited"}
    m = re.search(r"(\d+)(le|be)$", pix)
    out["bit_depth"] = int(m.group(1)) if m else (8 if pix else None)
    out["hdr_source"] = out["transfer"]["value"] in HDR_TRANSFERS
    out["unknown"] = [k for k in ("transfer", "primaries", "matrix", "range") if out[k]["how_known"] == "unknown"]
    return out


# ---------------------------------------------------------------------------------------------------------------------
# the measures (each a pure function of frames, so the tests need no movie)


def _transfer_to_linear(x: np.ndarray, transfer: str) -> np.ndarray:
    from .. import video   # torch-free
    return video.transfer_to_linear(x, transfer)


def _srgb_to_linear(x):
    x = np.clip(x, 0.0, 1.0)
    return np.where(x <= 0.04045, x / 12.92, ((x + 0.055) / 1.055) ** 2.4)


def _linear_to_srgb(x):
    x = np.clip(x, 0.0, 1.0)
    return np.where(x <= 0.0031308, 12.92 * x, 1.055 * np.maximum(x, 0.0031308) ** (1.0 / 2.4) - 0.055)


def cut_thumbnail(rgb8: np.ndarray, transfer: str, primaries: str) -> np.ndarray:
    """The thumbnail the product's cut detector compares (rudra/video.py Predictor.predict, VideoPredictor::prepare):
    the frame as the model's canonical sRGB code (rudra.sdr2hdr.canonicalize_sdr, full range), in Rec.2020, area-
    resized to 36 x 64, channels first. numpy in float64 where the Python runs torch in float32."""
    from .. import video   # torch-free
    from ..delivery.colorspace import rgb_to_rgb_matrix
    x = rgb8.astype(np.float64) / 255.0
    if transfer != "srgb":
        x = _linear_to_srgb(_transfer_to_linear(x, transfer))
    if primaries != "rec2020":
        x = _linear_to_srgb(_srgb_to_linear(x) @ rgb_to_rgb_matrix(primaries, "rec2020").T)
    return np.stack([video.area_mean(x[..., c]) for c in range(3)])


def noise_sigma(luma: np.ndarray, band: tuple[int, int] | None = None, min_pixels: int = NOISE_MIN_PIXELS):
    """Immerkaer's fast noise estimate (1996) in codes: the mean |Laplacian difference| over pixels that are not on an
    edge (the 10 % strongest Sobel gradients are left out), times sqrt(pi / 2) / 6. With `band`, only pixels whose
    luma lies in [lo, hi). None when fewer than `min_pixels` qualify."""
    import cv2
    y = luma.astype(np.float32)
    k = np.array([[1, -2, 1], [-2, 4, -2], [1, -2, 1]], np.float32)
    lap = np.abs(cv2.filter2D(y, -1, k, borderType=cv2.BORDER_REFLECT))[1:-1, 1:-1]
    gx = cv2.Sobel(y, cv2.CV_32F, 1, 0, ksize=3)[1:-1, 1:-1]
    gy = cv2.Sobel(y, cv2.CV_32F, 0, 1, ksize=3)[1:-1, 1:-1]
    grad = np.abs(gx) + np.abs(gy)
    keep = grad <= np.percentile(grad, 90)
    if band is not None:
        inner = y[1:-1, 1:-1]
        keep &= (inner >= band[0]) & (inner < band[1])
    n = int(np.count_nonzero(keep))
    if n < min_pixels:
        return None
    return float(math.sqrt(math.pi / 2.0) / 6.0 * lap[keep].mean())


def luma_codes(rgb8: np.ndarray, primaries: str = "rec709") -> np.ndarray:
    w = (0.2627, 0.6780, 0.0593) if primaries == "rec2020" else (0.2126, 0.7152, 0.0722)
    return rgb8.astype(np.float32) @ np.array(w, np.float32)


def global_motion(prev_luma: np.ndarray, luma: np.ndarray, scale: float, noise: float | None):
    """Global translation by phase correlation (OpenCV, Hann window) between two lumas at the motion width, in full-
    size pixels; and the share of the frame that moves on its own once that translation is taken out (a change over
    max(3 sigma, 3 codes), away from the border the shift uncovers)."""
    import cv2
    a, b = prev_luma.astype(np.float32), luma.astype(np.float32)
    win = cv2.createHanningWindow((a.shape[1], a.shape[0]), cv2.CV_32F)
    (dx, dy), response = cv2.phaseCorrelate(a, b, win)
    m = np.float32([[1, 0, dx], [0, 1, dy]])
    moved = cv2.warpAffine(a, m, (a.shape[1], a.shape[0]), flags=cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
    mx, my = int(math.ceil(abs(dx))) + 2, int(math.ceil(abs(dy))) + 2
    inner = (slice(my, a.shape[0] - my), slice(mx, a.shape[1] - mx))
    thr = max(3.0 * (noise or 0.0), 3.0)
    diff = np.abs(b[inner] - moved[inner])
    local = float(np.count_nonzero(diff > thr)) / max(diff.size, 1)
    return {"dx": dx * scale, "dy": dy * scale, "speed": math.hypot(dx, dy) * scale, "response": float(response),
            "local_share": local}


def clip_measures(rgb8: np.ndarray) -> dict:
    """Clipping and the levels of one frame: shares at full size; the largest clipped area at the clip_shape width."""
    import cv2
    top = rgb8.max(axis=2)
    n = top.size
    h, w = top.shape
    small = top
    if w > CLIP_SHAPE_WIDTH:
        small = cv2.resize(rgb8, (CLIP_SHAPE_WIDTH, max(1, round(h * CLIP_SHAPE_WIDTH / w))),
                           interpolation=cv2.INTER_AREA).max(axis=2)
    mask = (small >= CLIP_CODE).astype(np.uint8)
    largest = 0.0
    if mask.any():
        count, _, stats, _ = cv2.connectedComponentsWithStats(mask, connectivity=4)
        largest = float(stats[1:, cv2.CC_STAT_AREA].max()) / mask.size
    full = (top == 255).astype(np.uint8)
    core = 0
    if full.any():
        count, _, stats, _ = cv2.connectedComponentsWithStats(full, connectivity=8)
        areas = stats[1:, cv2.CC_STAT_AREA]
        core = int(areas[areas >= max(1, math.ceil(CORE_MIN_SHARE * n))].sum())
    p = np.percentile(top, [1, 50, 99])
    return {"clipped_share": float(np.count_nonzero(top >= CLIP_CODE)) / n,
            "full_white_share": float(np.count_nonzero(top == 255)) / n,
            "largest_clipped_area_share": largest,
            "fully_clipped_core_share": core / n,
            "crushed_share": float(np.count_nonzero(top <= CRUSHED_CODE)) / n,
            "black_share": float(np.count_nonzero(top == 0)) / n,
            "max_code_p1": float(p[0]), "max_code_p50": float(p[1]), "max_code_p99": float(p[2])}


# ---------------------------------------------------------------------------------------------------------------------
# the analyzer


class InputAnalyzer:
    """Feed 8-bit RGB frames in order; `samples` are the frame indices that get the full-size measures (noise,
    clipping, levels). Cuts and motion take every frame."""

    def __init__(self, identity: dict, samples: set[int] | None = None):
        self.identity = identity
        self.samples = samples
        tr, pr = identity["transfer"], identity["primaries"]
        # The cut detector needs a transfer; with none known it uses the one the 1.5 app would assume, and says so.
        self.cut_transfer = tr["value"] if tr["value"] in TRANSFERS else (
            "rec709" if tr["value"] is None else None)
        self.cut_primaries = pr["value"] or APP_1_5_ASSUMES["primaries"]
        self.cut_note = None if tr["how_known"] != "unknown" and pr["how_known"] != "unknown" else \
            "the cuts were found with the 1.5 app's assumed rec709 transfer and primaries, which hardly moves them"
        from .. import video   # torch-free
        self.smoother = video.ShadowSmoother(0.0, CUT_THRESHOLD, False)
        self.cuts: list[int] = []
        self.motion: list[dict] = []
        self.static_shares: list[float] = []
        self.sampled: list[dict] = []
        self.noise: dict[str, list[float]] = {b: [] for b in NOISE_BANDS}
        self.noise_all: list[float] = []
        self._prev = None   # (full-size codes, motion luma)
        self.n = 0
        self.size = None

    def add(self, rgb8: np.ndarray) -> None:
        import cv2
        rgb8 = np.ascontiguousarray(rgb8[..., :3])
        if rgb8.dtype != np.uint8:
            raise ValueError("frames are 8-bit RGB")
        index = self.n
        self.n += 1
        h, w = rgb8.shape[:2]
        if self.size is None:
            self.size = (h, w)
        if self.cut_transfer is None:   # an HDR source: RUDRA leaves it as it is, so there is nothing to cut for
            cut = index == 0
        else:
            _, cut = self.smoother.update(cut_thumbnail(rgb8, self.cut_transfer, self.cut_primaries), 1.0)
        if cut:
            self.cuts.append(index)
        primaries = self.identity["primaries"]["value"] or "rec709"
        mw = min(MOTION_WIDTH, w)
        luma_m = cv2.resize(luma_codes(rgb8, primaries), (mw, max(1, round(h * mw / w))), interpolation=cv2.INTER_AREA)
        if self._prev is not None and not cut and self._prev[0].shape == rgb8.shape:
            pcodes, pluma = self._prev
            self.static_shares.append(float(np.count_nonzero(
                np.abs(rgb8.astype(np.int16) - pcodes.astype(np.int16)).max(axis=2) <= STATIC_CODES)) / (h * w))
            m = global_motion(pluma, luma_m, w / mw, noise_sigma(luma_m, min_pixels=200))
            m["index"] = index
            self.motion.append(m)
        self._prev = (rgb8, luma_m)
        if self.samples is None or index in self.samples:
            rec = clip_measures(rgb8)
            rec["index"] = index
            luma = luma_codes(rgb8, primaries)
            for band, rng in NOISE_BANDS.items():
                s = noise_sigma(luma, rng)
                rec[f"noise_{band}"] = s
                if s is not None:
                    self.noise[band].append(s)
            s = noise_sigma(luma)
            if s is not None:
                self.noise_all.append(s)
            self.sampled.append(rec)

    def report(self, info: dict | None = None) -> dict:
        def q(v, p):
            return float(np.percentile(v, p)) if len(v) else None

        def med(key):
            v = [r[key] for r in self.sampled if r.get(key) is not None]
            return float(np.median(v)) if v else None

        def top(key):
            v = [r[key] for r in self.sampled if r.get(key) is not None]
            return float(max(v)) if v else None

        h, w = self.size or (0, 0)
        speeds = [m["speed"] for m in self.motion]
        local = [m["local_share"] for m in self.motion]
        source = {"frames": self.n, "width": w, "height": h, "colour": self.identity}
        if info:
            source.update(info)
        assumptions = []
        for k in self.identity["unknown"]:
            assumptions.append({"what": k, "known": False,
                                "app_1_5_assumes": self.identity[k].get("app_1_5_assumes"),
                                "this_report_assumes": "nothing" if k not in ("transfer", "primaries") else
                                "only for finding cuts (see measured.cuts.note)"})
        return _clean({
            "schema": SCHEMA, "version": VERSION,
            "source": source,
            "assumptions": assumptions,
            "measured": {
                "cuts": {"frames": self.cuts, "count": len(self.cuts), "rule": "the product's own: mean |difference| "
                         f"of the 36 x 64 canonical-code thumbnail at least {CUT_THRESHOLD} (video/convert.hpp "
                         "detect_cuts)", "note": self.cut_note},
                "noise_codes": {"by_band": {b: (float(np.median(v)) if v else None) for b, v in self.noise.items()},
                                "whole_frame": float(np.median(self.noise_all)) if self.noise_all else None,
                                "method": "Immerkaer 1996 on the luma code, edges left out; median over the sampled "
                                          "frames; full size"},
                "motion": {"global_speed_px_p50": q(speeds, 50), "global_speed_px_p95": q(speeds, 95),
                           "local_share_p50": q(local, 50), "local_share_p95": q(local, 95),
                           "phase_response_p50": q([m["response"] for m in self.motion], 50),
                           "static_share_p50": q(self.static_shares, 50),
                           "comparisons": len(self.motion),
                           "note": f"phase correlation at {MOTION_WIDTH} px wide; 'local' is what moves once the "
                                   "global shift is taken out; 'static' is the share whose source codes moved by at "
                                   f"most {STATIC_CODES} (the pixels the QA meter's still-pixel flicker can measure)"},
                "levels": {"clipped_share_p50": med("clipped_share"), "clipped_share_max": top("clipped_share"),
                           "largest_clipped_area_share_max": top("largest_clipped_area_share"),
                           "crushed_share_p50": med("crushed_share"),
                           "max_code_p1": med("max_code_p1"), "max_code_p50": med("max_code_p50"),
                           "max_code_p99": med("max_code_p99"), "sampled_frames": len(self.sampled)},
            },
            "to_be_inferred": {
                "fully_clipped_core_share_p50": med("fully_clipped_core_share"),
                "fully_clipped_core_share_max": top("fully_clipped_core_share"),
                "black_share_p50": med("black_share"),
                "note": "fully clipped areas (code 255, at least 5e-5 of the frame) hold no picture: the clip fill "
                        "extrapolates them, and AI fill, when it is on, generates them. Code 0 holds none either. "
                        "These are shares RUDRA will infer, not recover."},
            "not_measured": [
                {"what": "compression (codec block grid)", "why": "the native Compression QC measures it "
                                                                  "(core/block_grid)"},
                {"what": "still images' ICC profiles", "why": "the native reader measures them "
                                                              "(media/still_metadata)"},
                {"what": "dead pixels", "why": "the native finder measures them (core/dead_pixels)"}],
            "frames": self.sampled,
            "motion_frames": self.motion,
        })


def _clean(x):
    if isinstance(x, dict):
        return {k: _clean(v) for k, v in x.items()}
    if isinstance(x, (list, tuple)):
        return [_clean(v) for v in x]
    if isinstance(x, np.integer):
        return int(x)
    if isinstance(x, (float, np.floating)):
        f = float(x)
        return None if not math.isfinite(f) else float(f"{f:.6g}")
    if isinstance(x, np.bool_):
        return bool(x)
    return x


# ---------------------------------------------------------------------------------------------------------------------
# reading a movie or a folder


def probe(movie: Path) -> dict:
    r = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-count_packets", "-show_entries",
                        "stream=width,height,pix_fmt,color_space,color_transfer,color_primaries,color_range,"
                        "r_frame_rate,nb_read_packets,codec_name", "-of", "json", str(movie)],
                       capture_output=True, text=True, check=True)
    streams = json.loads(r.stdout).get("streams", [])
    if not streams:
        raise ValueError(f"{movie}: no video stream")
    return streams[0]


def scale_options(stream: dict) -> str:
    """The app's decode (media/src/sequence.cpp video_rgb_scale_options): the movie's own matrix and range, BT.709
    from 720 lines when untagged."""
    pix, cs = stream.get("pix_fmt", ""), stream.get("color_space") or ""
    if pix.startswith(("rgb", "bgr", "gbr", "argb", "abgr", "gray", "ya")):
        return ""
    matrix = {"bt709": "bt709", "bt2020nc": "bt2020", "bt2020c": "bt2020", "smpte170m": "bt601",
              "bt470bg": "bt601", "smpte240m": "smpte240m", "fcc": "fcc"}.get(cs)
    if matrix is None:
        matrix = "bt709" if int(stream.get("height", 0)) >= 720 or int(stream.get("width", 0)) > 1024 else "bt601"
    cr = stream.get("color_range") or ""
    full = cr == "pc" or (cr != "tv" and pix.startswith("yuvj"))
    return f"scale=in_color_matrix={matrix}:in_range={'full' if full else 'limited'}:out_range=full"


def movie_frames(movie: Path, stream: dict):
    w, h = int(stream["width"]), int(stream["height"])
    cmd = ["ffmpeg", "-v", "error", "-nostdin", "-i", str(movie), "-map", "0:v:0"]
    vf = scale_options(stream)
    if vf:
        cmd += ["-vf", vf]
    cmd += ["-pix_fmt", "rgb24", "-f", "rawvideo", "-"]
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE)
    n = w * h * 3
    try:
        while True:
            b = p.stdout.read(n)
            if len(b) < n:
                break
            yield np.frombuffer(b, np.uint8).reshape(h, w, 3)
    finally:
        p.stdout.close()
        p.wait()


def folder_frames(files: list[Path]):
    import cv2
    for f in files:
        img = cv2.imread(str(f), cv2.IMREAD_UNCHANGED)
        if img is None or img.dtype != np.uint8 or img.ndim != 3:
            raise ValueError(f"{f}: not an 8-bit colour image")
        yield np.ascontiguousarray(img[..., 2::-1][..., :3])


def spread(n: int, k: int) -> set[int]:
    """Up to k indices spread evenly over n frames, the first and last included (core/highlight_end's rule)."""
    if n <= k:
        return set(range(n))
    return {round(i * (n - 1) / (k - 1)) for i in range(k)}


def format_markdown(r: dict, name: str) -> str:
    s, m, inf = r["source"], r["measured"], r["to_be_inferred"]
    c = s["colour"]

    def part(k):
        v = c[k]
        if v["how_known"] == "unknown":
            return f"**unknown** (tag {v['tag'] or 'none'}; the 1.5 app would assume {v.get('app_1_5_assumes')})"
        return f"{v['value']} ({v['how_known']}{', tag ' + str(v['tag']) if v.get('tag') else ''})"

    out = [f"# Input analysis: {name}", "",
           f"{s['frames']} frames, {s['width']} × {s['height']}"
           + (f", {s['fps']} fps" if s.get("fps") else "") + (f", {s['codec']}" if s.get("codec") else "")
           + f", {c['bit_depth']}-bit. Schema {r['schema']} v{r['version']}.", "",
           "## Source (what the file says)", "",
           f"- Transfer: {part('transfer')}", f"- Primaries: {part('primaries')}", f"- Matrix: {part('matrix')}",
           f"- Range: {part('range')}"]
    if c["hdr_source"]:
        out.append("- An HDR source: RUDRA leaves it as it is.")
    if r["assumptions"]:
        out += ["", f"**Not known: {', '.join(a['what'] for a in r['assumptions'])}.** This report assumes nothing "
                "for them, except the cut detector's transfer. Deliver should not either: confirm them first."]
    mo, lv, nz = m["motion"], m["levels"], m["noise_codes"]

    def f(v, nd=3, unit=""):
        return "–" if v is None else (f"{v:.{nd}f}{unit}" if isinstance(v, float) else f"{v}{unit}")

    out += ["", "## Measured", "",
            f"- Cuts: {m['cuts']['count']} shot(s), starting at frames {m['cuts']['frames'][:20]}"
            + (" …" if m["cuts"]["count"] > 20 else "") + "." + (f" ({m['cuts']['note']}.)" if m["cuts"]["note"] else ""),
            f"- Noise (luma codes, σ): shadows {f(nz['by_band']['shadows'], 2)}, mid-tones "
            f"{f(nz['by_band']['midtones'], 2)}, highlights {f(nz['by_band']['highlights'], 2)}; whole frame "
            f"{f(nz['whole_frame'], 2)}.",
            f"- Motion: global speed p50 {f(mo['global_speed_px_p50'], 2, ' px')}, p95 "
            f"{f(mo['global_speed_px_p95'], 2, ' px')} a frame; moving on its own p50 "
            f"{f((mo['local_share_p50'] or 0) * 100, 1, ' %')}, p95 {f((mo['local_share_p95'] or 0) * 100, 1, ' %')}; "
            f"holding still (≤ {STATIC_CODES} code) p50 {f((mo['static_share_p50'] or 0) * 100, 1, ' %')}.",
            f"- Levels (max of R, G, B): p1 {f(lv['max_code_p1'], 0)}, median {f(lv['max_code_p50'], 0)}, p99 "
            f"{f(lv['max_code_p99'], 0)}; at code ≥ {CLIP_CODE}: median {f((lv['clipped_share_p50'] or 0) * 100, 2, ' %')},"
            f" most {f((lv['clipped_share_max'] or 0) * 100, 2, ' %')}; largest clipped area "
            f"{f((lv['largest_clipped_area_share_max'] or 0) * 100, 2, ' %')} of the frame; crushed (≤ {CRUSHED_CODE}) "
            f"median {f((lv['crushed_share_p50'] or 0) * 100, 2, ' %')}. {lv['sampled_frames']} frames sampled.",
            "", "## What RUDRA will infer (not recover)", "",
            f"- Fully clipped areas: median {f((inf['fully_clipped_core_share_p50'] or 0) * 100, 3, ' %')}, most "
            f"{f((inf['fully_clipped_core_share_max'] or 0) * 100, 3, ' %')} of the frame.",
            f"- Code 0: median {f((inf['black_share_p50'] or 0) * 100, 3, ' %')}.",
            "", "## Not measured here", ""]
    out += [f"- {x['what']}: {x['why']}." for x in r["not_measured"]]
    return "\n".join(out) + "\n"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("input", type=Path, help="a movie, or a folder of 8-bit frames")
    ap.add_argument("--pattern", default="*.png", help="the frames in a folder")
    ap.add_argument("--samples", type=int, default=12, help="frames that get the full-size measures (spread evenly)")
    ap.add_argument("--transfer", choices=TRANSFERS, help="the source's transfer, when you know it")
    ap.add_argument("--primaries", choices=PRIMARIES, help="the source's primaries, when you know them")
    ap.add_argument("--out", type=Path, help="folder for input_analysis.json and .md (default: beside the input)")
    a = ap.parse_args(argv)
    info: dict[str, Any] = {"path": str(a.input)}
    if a.input.is_dir():
        files = sorted(a.input.glob(a.pattern))
        if not files:
            print(f"no frames matching {a.pattern} in {a.input}", file=sys.stderr)
            return 2
        identity = colour_identity({"pix_fmt": "rgb24"}, a.transfer, a.primaries)   # RGB frames: no matrix
        n, frames = len(files), folder_frames(files)
    else:
        stream = probe(a.input)
        identity = colour_identity(stream, a.transfer, a.primaries)
        n = int(stream.get("nb_read_packets") or 0)
        num, _, den = (stream.get("r_frame_rate") or "0/1").partition("/")
        info.update({"codec": stream.get("codec_name"), "pix_fmt": stream.get("pix_fmt"),
                     "fps": round(float(num) / float(den or 1), 3) if float(den or 1) else None})
        frames = movie_frames(a.input, stream)
    analyzer = InputAnalyzer(identity, spread(n, a.samples) if n else None)
    for fr in frames:
        analyzer.add(fr)
    report = analyzer.report(info)
    out = a.out or (a.input if a.input.is_dir() else a.input.parent)
    out.mkdir(parents=True, exist_ok=True)
    stem = "input_analysis" if a.input.is_dir() else f"{a.input.stem}_input_analysis"
    jp, mp = out / f"{stem}.json", out / f"{stem}.md"
    for p in (jp, mp):
        if p.exists():
            print(f"{p} exists; a report is never overwritten (choose --out)", file=sys.stderr)
            return 2
    jp.write_text(json.dumps(report, indent=1) + "\n", encoding="utf-8")
    mp.write_text(format_markdown(report, a.input.name), encoding="utf-8")
    unknown = identity["unknown"]
    print(f"{jp}" + (f" (unknown: {', '.join(unknown)})" if unknown else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
