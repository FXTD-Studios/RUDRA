"""Fill a RUDRA master: a folder of EXR frames (or one EXR) -> a new folder, same names.

    python -m rudra.genfill.run --master <dir|file.exr> --out <new dir> --base <Wan2.1-VACE-1.3B-diffusers>
                                --lora <rudra_genfill.safetensors> [--tau-high 250] [--tau-low -1]
                                [--blend-high 255] [--blend-low 0] [--feather 0]
                                [--prompt-highlight "..."] [--prompt-shadow "..."] [--seed 0] [--steps 30]
                                [--window 33] [--overlap 8] [--max-area 399360] [--focus frame|region|areas]
                                [--device auto] [--json]

What it does, per window of frames (33, overlapping 8):
  1. The master's own SDR view (the ACES 2.0 SDR view, 8-bit codes) gives the fill regions:
     codes >= tau_high (clipped) and <= tau_low (crushed), dilated, steadied in time.
  2. The model sees the exact (analytic) inverse of those codes, log-encoded, at a working size
     (<= 832 x 480 area by default), and the region mask; the frames the previous window
     already filled come in as kept frames (mask 0), so windows join without a seam.
     --focus region: the model sees only the box around what the shot fills (one box for the
     whole shot), so the working size is spent there: more detail in a sky that is part of the frame.
     --focus areas (8 Nov 2026): one box per group of clipped areas (a lamp, a window, a sky), each
     drawn on its own at up to the working size, so two lamps at opposite edges of a 4K frame are
     each drawn at full resolution instead of sharing one box nearly as big as the frame.
  3. The fill is decoded, brought to full size and blended into the master with
     composite.r_safe_blend: no 8-bit code of the master's SDR view changes (the R contract).
Pixels the fill does not touch are copied bit for bit (gamut, half/float as written).
Each frame gains `rudra.generated` (the blend weight: 1 = invented by the fill) and its
`rudra.reconstructed` becomes max(old, generated). genfill.json records everything.

--json: one JSON object per line on stdout (ready / progress / done / error) for the app.

--region-rerender (v4, 9 Nov 2026; configs/experiments/research_genfill_v4_20261109.json): the other
contract. The regions come from the SOURCE's own codes (--source: the movie or the folder of stills
the master was made from; the master's ACES round trip is not the source on a BT.1886 master), the
model's condition matches the route (--condition bt1886: code ^ 2.4, the app's default analytic
reading; aces: the ACES 2.0 inverse), the fill is blended plainly inside the whole mask with a
feather (composite.plain_blend): the SDR codes inside the mask are NOT kept, outside it every pixel
is the master's bit for bit. No brightness estimator, no gain cap: the model's own level. For a
LoRA trained for it (v4); with v1-v3 it draws nothing useful (measured 9 Nov).
--rerender-hue source [--rerender-colour <0..1>], --rerender-level <x white>, --rerender-smooth <0..1>
(10 Nov 2026, after the v4 gates on 09V; composite.finish_rerender): the fill takes the source's
colour (with a share of the model's own), its level is <x white> with the model's detail on it,
crossfaded into the master by the
source's code (the master at tau_high, the whole fill at code 253), and it follows the previous frame. With a level the fill acts
only where the source is near white in every channel (composite.neutral_weight): a saturated
highlight is left to the master. All off by default: the model's own colour and level.
--rerender-rise <stops> (13 Nov 2026): with a level, the full-code core keeps climbing with its depth
instead of sitting flat at the level (sky glare read as a mask-shaped plate). Off by default.
--rerender-calm <0..1> (15 Nov 2026): where the source holds still and the fill would jump, this share of
the previous frame's fill is kept (the model's detail flickering inside moving highlights). Off by default.
--rerender-align (1.2.8, 21 Nov 2026): with --rerender-independent, each window is lined up with the one
before it (a shift, measured on the frames they share) before the two are crossfaded. On 09V v4.3's last
window drew its own horizon ~3.9 px higher and the crossfade slid one into the other while the camera
stood still. Tried on the GPU (21 Nov 2026): the shift follows the clouds, not the sea, and over the shot
it moved the horizon more than it saved (frames 0-74: 1.7 -> 3.4 px; 75-96: 3.9 -> 2.5 px). Off by
default and off in the app; kept for the experiments that follow (a longer overlap, the sea band alone).
--rerender-follow <0..1> (1.2.9, 22 Nov 2026): with --rerender-independent, each window continues the one
before it. The frames the two share are the previous window's picture (VAE-encoded, the whole latent
frames the overlap covers: 1 + (overlap - 1) // 4 of them) and for this share of the steps they are held
there, noised to each step's level (model.denoise known/pin), so the rest of the window is drawn to follow
them: the same horizon, the same clouds, the same lamp. The model finishes the shared frames itself after
that and the seam is crossfaded as before. 09V 1.2.8: the sky changes character and the horizon steps at
the joins (frames 25, 50, 75), the lamp pumps in the last window. Off by default (0). On the GPU (22 Nov
2026, 09V): with the 8-frame overlap only 5 frames are held and the joins barely moved (horizon range 4.4 ->
3.9 px; the worst join, at frame 83, horizon 2.18 -> 2.04 px, lamp p99 0.40 -> 0.39 stops).
--rerender-full-last (1.2.9, 22 Nov 2026): the last window is a whole window started earlier (09V: 64-96,
not 75-96 padded with 3 copies of frame 96), so it shares 19 frames with the one before; with
--rerender-follow 17 of them are held. The worst join of 09V 1.2.8 is the one into that short window.
--rerender-cap-master, --mask-first-frame (1.3, 24 Nov 2026; research_genfill_v5e_20261124.json):
the learned route. v5 failed there (research_genfill_v5_learned_20261123): the learned master rebuilds a
clipped area itself, brighter than the fill's level and unsteady near the clip, and its share of the
crossfade came through as flicker and a rim brighter than the core; a newly clipped pixel showed that
master for one frame before the mask took it. The first keeps the master's share at or under the fill
(composite.finish_rerender cap), the second takes a pixel into the mask at its first clipped frame
(masks.TemporalMask). The app sets both on the learned route with v5 only.
--rerender-blend-still <0..1>, --rerender-hold-calm <0..1> (1.3, 24 Nov 2026; research_genfill_v5e_20261124.json):
both routes. v5 flickered on 01V and 03V (T 0.164, 0.173 on the analytic route; neither was among its four check
shots). The crossfade's mix follows the source's code, which the codec moves 1-2 codes on a still shot; the
first settles it while that code stays near where it was (composite.finish_rerender blend_still), the second
holds the inside of a thin clipped shape more (hold_calm). The app sets both with v5: 0.95 and 0.95.
"""
from __future__ import annotations

import argparse
import json
import math
import os
import sys
import threading
import time
from collections import deque
from concurrent.futures import ThreadPoolExecutor
from dataclasses import asdict, dataclass
from pathlib import Path

import numpy as np

from . import encoding
from .composite import RERENDER_HUES, detail_keep_weight, finish_rerender, neutral_weight, plain_blend, r_safe_blend, white_scale
from .masks import MaskSettings, TemporalMask, blend_core, feather


@dataclass
class Rerender:
    """--region-rerender: where the codes come from and what the model is conditioned on."""
    source: str            # the movie, or the folder of stills, the master was made from
    condition: str = 'bt1886'   # 'bt1886' (code ^ 2.4) or 'aces' (the ACES 2.0 inverse)
    hue: str = 'model'     # 'source': the fill's luminance with the source's colour (composite.finish_rerender)
    colour: float = 0.0    # with hue 'source': the share of the model's own colour kept, 0..1
    level: float = 0.0     # > 0: the level where the source is clipped, in the master's SDR whites; 0 keeps the model's own
    smooth: float = 0.0    # > 0: the fill's log luminance follows the previous frame's (EMA share kept)
    start: int = 0         # the source frame the master's first frame was made from (the app's preview of one frame)
    dip: float = 0.0       # > 0: the fill's fine detail at most this many stops under its surroundings (finish_rerender)
    still: float = 0.0     # > 0: the share of the previous frame kept where the source holds still (finish_rerender)
    independent: bool = False   # every window from the source alone, the overlaps crossfaded (not chained)
    rise: float = 0.0      # > 0: with a level, the full-code core climbs up to this many stops with its depth (finish_rerender)
    calm: float = 0.0      # > 0: the share of the previous frame kept where the source holds still and the fill would jump (finish_rerender)
    keep_detail: bool = False   # 1.2.7: thin, broken-up and small parts of the region keep the master (composite.detail_keep_weight)
    align: bool = False    # 1.2.8: with independent windows, each one lined up with the previous (window_alignment); tried, off in the app
    follow: float = 0.0    # 1.2.9: > 0, with independent windows, each continues the previous over the frames they share (model.denoise known/pin): the share of the steps held
    full_last: bool = False   # 1.2.9: the last window a whole window, sharing more frames with the previous (plan_windows full_last)
    hold_clipped: bool | str = False   # 1.3: with calm, still clipped pixels held whatever their trust (finish_rerender hold): '' / False off, 'all' (v5b research), 'thin' (the app's with v5), 'dips', 'release'
    steady: int = 0        # 1.3 (AI fill v5): > 1, the median of the fill's last frames where the source clips and holds still (finish_rerender steady)
    cap_master: bool = False   # 1.3 (24 Nov 2026), the learned route: the master's share never over the fill's own value (finish_rerender cap)
    blend_still: float = 0.0   # 1.3 (24 Nov 2026): the crossfade's mix keeps this share of the previous frame's where its code holds still (finish_rerender blend_still)
    hold_calm: float = 0.0     # 1.3 (24 Nov 2026): with hold_clipped, the share a held pixel keeps for a jump instead of calm (finish_rerender hold_calm)
    fast_low: bool = False     # 1.5 (v6): finish_rerender's 64-px blur at a quarter of the size (at most 0.007 stop; off for v5)
    level_master: bool = False   # 1.5 Step 17: with a level, the detail on the master's own level (finish_rerender level_master)
    from_code: int = 0           # 1.5 Step 17: the crossfade from this code (0: tau_high) ...
    full_code: int = 0           # ... to this one (0: RERENDER_FULL_CODE); Step 17: 250 to 255
    isolated_lights: bool = False
    CONDITIONS = ('bt1886', 'aces')


HOLD_MODES = ('all', 'thin', 'dips', 'release')


def hold_mode(v) -> str:
    """--rerender-hold-clipped / the server's rerender_hold_clipped: '' (off), or one of HOLD_MODES; true is 'all'
    (v5b, as it ran on 23 Nov 2026)."""
    if v is True:
        return 'all'
    if v in (None, False, '', 'off', 0):
        return ''
    v = str(v)
    if v not in HOLD_MODES:
        raise ValueError(f'rerender hold must be off or one of {", ".join(HOLD_MODES)}, not {v!r}')
    return v


class SourceCodes:
    """The source's 8-bit codes per frame index, (H, W, 3) uint8 at the master's size, decoded as the
    engine reads them (rudra.genfill.decode: a movie through ffmpeg, stills through OpenCV)."""

    def __init__(self, source: Path, count: int, size, start: int = 0):
        from rudra.genfill.decode import decode_frames, decode_movie, FRAME_EXT
        # start (12 Nov 2026): a master that is part of the shot (the app previews the frame at the
        # playhead) begins at that source frame; index i here is still the master's own.
        if start < 0:
            raise ValueError('the source start frame cannot be negative')
        self.source, self.size, self.start = Path(source), tuple(size), int(start)
        self.count = count + self.start
        self.movie = self.source.is_file()
        if not self.movie:
            n = len([p for p in self.source.iterdir() if p.suffix.lower() in FRAME_EXT])
            if n < self.count:
                raise ValueError(f'{source}: {n} frames, the master needs {self.count}')
        self._decode_frames, self._decode_movie = decode_frames, decode_movie
        self._cache = {}

    def __getitem__(self, i: int) -> np.ndarray:
        i = i + self.start
        if i not in self._cache:
            block = 16 if self.movie else 1
            first = (i // block) * block
            frames = (self._decode_movie if self.movie else self._decode_frames)(self.source, first, min(block, self.count - first))
            if not frames:
                raise ValueError(f'{self.source}: frame {i} could not be decoded')
            for k, f in enumerate(frames):
                self._cache[first + k] = self._fit(f)
            for k in [k for k in self._cache if k < first - block]:
                del self._cache[k]
        return self._cache[i]

    def _fit(self, codes01: np.ndarray) -> np.ndarray:
        import cv2
        if codes01.shape[:2] != self.size:
            # 7 Dec 2026: a master of another size is its source resized (Deliver's Output size keeps the shape). A
            # source of another shape is not the one the master was made from: the fill would be drawn from another
            # picture, squeezed to fit, with no word about it.
            (h, w), (H, W) = codes01.shape[:2], self.size
            if abs(w * H - W * h) > 0.02 * W * h:
                raise ValueError(f'{self.source}: its frames are {w} x {h}, not the shape of the master ({W} x {H}); '
                                 'it is not the source this master was made from')
            codes01 = cv2.resize(codes01, (self.size[1], self.size[0]), interpolation=cv2.INTER_AREA)
        return np.rint(np.clip(codes01, 0, 1) * 255).astype(np.uint8)


def condition_of(codes: np.ndarray, condition: str, view) -> np.ndarray:
    """The model's condition for 8-bit codes (H, W, 3): ACEScg float32."""
    if condition == 'aces':
        return view.inverse(codes.astype(np.float32) / 255.0)
    from rudra.delivery.colorspace import convert
    return convert(np.power(codes.astype(np.float32) / 255.0, 2.4), 'rec709', 'ap1').astype(np.float32)

AP0_RED_X = 0.7347
MASK = 'rudra.reconstructed'
GENERATED = 'rudra.generated'
# RUDRA 1.1 (5 Nov 2026): rudra.generated split by region; the two always sum to it exactly.
GENERATED_PARTS = ('rudra.generated.highlight', 'rudra.generated.shadow')
# 1.5: the master's picture before the fill, kept as a layer of the filled ACEScg frame when asked (--keep-master-layer)
MASTER_LAYER = ('master.R', 'master.G', 'master.B')


def mask_file(frame: Path) -> Path:
    """ACES 2065-1 (ST 2065-4) frames are RGB only: their mask, and the fill's channels, are in mask/<frame>.exr
    (as native/cli/aces_v2_deliver.cpp aces_mask_file writes the master's: R = G = B = rudra.reconstructed)."""
    return Path(frame).parent / 'mask' / Path(frame).name


# -------------------------------------------------------------------------------- EXR I/O
def read_frame(path: Path) -> dict:
    import OpenEXR
    with OpenEXR.File(str(path), separate_channels=True) as f:
        header = dict(f.header())
        ch = {k: np.array(c.pixels) for k, c in f.channels().items()}
    for c in 'RGB':
        if c not in ch:
            raise ValueError(f'{path}: no {c} channel')
    # ACES writers wrap custom attributes in a JSON string, RGB writers store them directly.
    provenance = header.get('rudra:provenance', '')
    if isinstance(provenance, (bytes, str)) and provenance and 'rudra:reflectionReconstruction' not in header:
        try:
            tags = json.loads(provenance)
        except (ValueError, TypeError):
            tags = {}
        if isinstance(tags, dict) and 'rudra:reflectionFill' in tags:
            header['rudra:reflectionFill'] = tags['rudra:reflectionFill']
    chroma = header.get('chromaticities')
    gamut = 'ap0' if chroma is not None and abs(float(chroma[0]) - AP0_RED_X) < 1e-3 else 'ap1'
    sidecar = []
    if gamut == 'ap0' and mask_file(path).is_file():   # 1.5: the AP0 frame's mask and fill channels, read in beside it
        with OpenEXR.File(str(mask_file(path)), separate_channels=True) as f:
            side = {k: np.array(c.pixels) for k, c in f.channels().items()}
        if MASK not in side and 'R' in side:
            side[MASK] = side['R']
        for k, v in side.items():
            if k not in 'RGB' and k not in ch:
                ch[k] = v
                sidecar.append(k)
    rgb = np.stack([ch['R'], ch['G'], ch['B']], -1).astype(np.float32)
    if gamut == 'ap0':
        from rudra.delivery.colorspace import convert
        rgb_ap1 = convert(rgb, 'ap0', 'ap1')
    else:
        rgb_ap1 = rgb
    return {'path': path, 'header': header, 'channels': ch, 'gamut': gamut, 'ap1': rgb_ap1,
            'dtype': ch['R'].dtype, 'sidecar': sidecar}


def write_frame(path: Path, fr: dict, out_ap1: np.ndarray, alpha: np.ndarray, attrs: dict,
                highlight: np.ndarray | None = None, keep_master_layer: bool = False):
    """Write the filled frame and return the number of pixels whose stored RGB changed.
    Pixels outside the fill keep their original bits.
    highlight: the frame's highlight fill region (bool); then rudra.generated.highlight / .shadow
    split rudra.generated between the regions (one of them is it, the other 0, per pixel).
    1.5: an ACES 2065-1 frame stays RGB only (ST 2065-4); its mask and the fill's channels go to mask/<frame>.exr.
    keep_master_layer (1.5, ACEScg only): the picture before the fill as master.R/G/B."""
    import OpenEXR
    ch = {k: v.copy() for k, v in fr['channels'].items()}
    if keep_master_layer and fr['gamut'] != 'ap0':
        for c, m in zip('RGB', MASTER_LAYER):
            ch.setdefault(m, fr['channels'][c].copy())
    idx = alpha > 0
    changed_pixels = 0
    if idx.any():
        rgb = out_ap1[idx]
        if fr['gamut'] == 'ap0':
            from rudra.delivery.colorspace import convert
            rgb = convert(rgb, 'ap1', 'ap0')
        # Count RGB changes after conversion and channel rounding. Alpha still
        # records model coverage, even where the result equals the master.
        changed = np.zeros(len(rgb), dtype=bool)
        for i, c in enumerate('RGB'):
            values = rgb[:, i].astype(ch[c].dtype)
            changed |= values != ch[c][idx]
            ch[c][idx] = values
        changed_pixels = int(np.count_nonzero(changed))
    old = ch.get(MASK)
    gen = alpha.astype(old.dtype if old is not None else np.float32)
    ch[MASK] = np.maximum(old, gen) if old is not None else gen
    ch[GENERATED] = gen
    if highlight is not None:
        hi = np.asarray(highlight, bool)
        ch[GENERATED_PARTS[0]] = np.where(hi, gen, 0).astype(gen.dtype)
        ch[GENERATED_PARTS[1]] = np.where(hi, 0, gen).astype(gen.dtype)
    header = {k: v for k, v in fr['header'].items() if k not in ('channels', 'dataWindow', 'displayWindow')}
    # The filled frame keeps its master's compression (1.3.2, 28 Nov 2026: Deliver writes every OpenEXR one, and the
    # app reads them all back). A lossy master stays lossy here: the fill is drawn on what was written.
    header['compression'] = fr['header'].get('compression', OpenEXR.NO_COMPRESSION)
    if header.pop('rudra:reflectionFill', None) is not None:
        header['rudra:reflectionReconstruction'] = 'masked AI detail v1'
    header['type'] = OpenEXR.scanlineimage
    for k, v in attrs.items():
        header[k] = str(v)
    # Written as <name>.part and renamed when whole (28 Oct 2026): a stop or a crash
    # never leaves a short frame under a finished name.
    side = {}
    if fr['gamut'] == 'ap0':
        side = {k: ch.pop(k) for k in list(ch) if k not in ('R', 'G', 'B', 'A')}
    part = path.with_name(path.name + '.part')
    OpenEXR.File(header, ch).write(str(part))
    os.replace(part, path)
    if side:
        m = side[MASK]
        side.update({'R': m, 'G': m, 'B': m})
        mf = mask_file(path)
        mf.parent.mkdir(parents=True, exist_ok=True)
        mh = {'compression': OpenEXR.ZIP_COMPRESSION, 'type': OpenEXR.scanlineimage,
              'rudra:mask': f'{MASK} and the fill channels of {path.name} (ACES 2065-1 is RGB only)'}
        mpart = mf.with_name(mf.name + '.part')
        OpenEXR.File(mh, side).write(str(mpart))
        os.replace(mpart, mf)
    return changed_pixels


# ------------------------------------------------------------------------------ planning
def plan_windows(n: int, window: int, overlap: int, full_last: bool = False) -> list[tuple[int, int, int]]:
    """Frames 0..n-1 -> [(start, first_new, end)]: the window reads [start, end), writes
    [first_new, end). Every frame is written once; windows are at most `window` frames.
    full_last (1.2.9): the last window is a whole window, started earlier (n - window) so it shares more
    frames with the one before, instead of a short window padded with copies of the shot's last frame
    (09V, 97 frames: 75-96, 22 frames padded to 25; the worst join of the shot, at frame 83)."""
    if window < 1 or (window - 1) % 4:
        raise ValueError('window must be 4k+1')
    if not 0 <= overlap < window:
        raise ValueError('overlap must be in [0, window)')
    out, written = [], 0
    while written < n:
        start = max(0, written - overlap) if written else 0
        if full_last and written and start + window > n:
            start = max(0, min(start, n - window))
        end = min(n, start + window)
        out.append((start, written, end))
        written = end
    return out


def pad_len(k: int) -> int:
    """The smallest 4j+1 >= k (the VAE's frame count)."""
    return k if (k - 1) % 4 == 0 else k + (4 - (k - 1) % 4)


def working_size(h: int, w: int, max_area: int, multiple: int = 16) -> tuple[int, int]:
    """The largest size of the frame's aspect, multiples of `multiple`, within max_area (never upscaled
    past the next multiple)."""
    s = min(1.0, math.sqrt(max_area / float(h * w)))
    return (max(multiple, int(h * s // multiple) * multiple),
            max(multiple, int(w * s // multiple) * multiple))


FOCUS = ('frame', 'region', 'areas')   # what the model sees: the whole frame, the box around what it fills
                                       # (7 Nov 2026), or one box per group of areas (8 Nov 2026)
FOCUS_MARGIN = 0.15           # context around the box, a share of its own size each side ...
FOCUS_MIN_MARGIN = 48         # ... and at least this many pixels
FOCUS_MIN_SIDE = 256          # a thin strip gets this much of the frame around it, at least
FOCUS_MAX_SHARE = 0.6         # a box this much of the frame or more: the whole frame is as good
FOCUS_COVER = 0.9             # the box takes the largest areas until this share of the shot's mask
FOCUS_MAX_BOXES = 8           # --focus areas: at most this many boxes (closest ones merge first); each is
                              # one more model run per window, so the time grows with the count


def _grow(a: int, b: int, size: int, extra: int) -> tuple[int, int]:
    """[a, b) with context each side (FOCUS_MARGIN of its size, at least FOCUS_MIN_MARGIN + extra),
    at least FOCUS_MIN_SIDE long, shifted to stay inside [0, size)."""
    m = max(FOCUS_MIN_MARGIN + extra, int(np.ceil(FOCUS_MARGIN * (b - a))) + extra)
    a, b = a - m, b + m
    short = FOCUS_MIN_SIDE - (b - a)
    if short > 0:
        a, b = a - short // 2, b + short - short // 2
    if a < 0:
        a, b = 0, b - a
    if b > size:
        a, b = max(0, a - (b - size)), size
    return max(0, a), min(size, b)


def focus_box(union: np.ndarray, extra: int = 0, cover: float = FOCUS_COVER) -> tuple[int, int, int, int] | None:
    """The shot's fill masks, OR-ed over every frame (H, W bool) -> (y0, y1, x0, x1): a box with
    context around the largest connected areas, taken until `cover` of the mask is in them, the same
    box for every frame so the fill moves as one picture. Specks far from them (a lamp, a glint) do
    not stretch it to the whole frame; the fill leaves them to the master (genfill.json says how
    much). None when there is nothing to fill or the box is most of the frame (the whole frame is
    then no worse). `extra`: pixels the blend reaches past the masks (the feather), inside the box."""
    import cv2
    H, W = union.shape
    n, _, st, _ = cv2.connectedComponentsWithStats(union.astype(np.uint8), connectivity=8)
    if n <= 1:
        return None
    total, got = float(st[1:, 4].sum()), 0.0
    y0, y1, x0, x1 = H, 0, W, 0
    for k in np.argsort(-st[1:, 4], kind='stable') + 1:
        x, y, w, h, a = (int(v) for v in st[k])
        y0, y1, x0, x1 = min(y0, y), max(y1, y + h), min(x0, x), max(x1, x + w)
        got += a
        if got >= cover * total:
            break
    y0, y1 = _grow(y0, y1, H, extra)
    x0, x1 = _grow(x0, x1, W, extra)
    if (y1 - y0) * (x1 - x0) >= FOCUS_MAX_SHARE * H * W:
        return None
    return y0, y1, x0, x1


def _overlap(a, b) -> bool:
    """Two (y0, y1, x0, x1) boxes share a pixel."""
    return a[0] < b[1] and b[0] < a[1] and a[2] < b[3] and b[2] < a[3]


def _merge(a, b):
    """The smallest box holding both."""
    return min(a[0], b[0]), max(a[1], b[1]), min(a[2], b[2]), max(a[3], b[3])


def _area(b) -> int:
    return (b[1] - b[0]) * (b[3] - b[2])


def focus_boxes(union: np.ndarray, extra: int = 0, cover: float = FOCUS_COVER,
                max_boxes: int = FOCUS_MAX_BOXES) -> list[tuple[int, int, int, int]] | None:
    """--focus areas (8 Nov 2026): the shot's fill masks, OR-ed over every frame -> boxes that do not
    overlap, one per group of connected areas, each with context (as focus_box), the same boxes for
    every frame. The largest areas are taken until `cover` of the mask is in them; boxes that overlap
    merge, and while there are more than `max_boxes` the pair whose merged box grows least merges.
    None when there is nothing to fill or the boxes cover most of the frame (the whole frame is then
    no worse). Each box is drawn on its own at up to the working size."""
    import cv2
    H, W = union.shape
    n, _, st, _ = cv2.connectedComponentsWithStats(union.astype(np.uint8), connectivity=8)
    if n <= 1:
        return None
    total, got, boxes = float(st[1:, 4].sum()), 0.0, []
    for k in np.argsort(-st[1:, 4], kind='stable') + 1:
        x, y, w, h, a = (int(v) for v in st[k])
        boxes.append(_grow(y, y + h, H, extra) + _grow(x, x + w, W, extra))
        got += a
        if got >= cover * total:
            break
    changed = True
    while changed:                                   # overlapping boxes become one
        changed = False
        for i in range(len(boxes)):
            for j in range(i + 1, len(boxes)):
                if _overlap(boxes[i], boxes[j]):
                    boxes[i] = _merge(boxes[i], boxes.pop(j))
                    changed = True
                    break
            if changed:
                break
        if not changed and len(boxes) > max_boxes:   # too many: merge the cheapest pair
            i, j = min(((i, j) for i in range(len(boxes)) for j in range(i + 1, len(boxes))),
                       key=lambda p: _area(_merge(boxes[p[0]], boxes[p[1]])) - _area(boxes[p[0]]) - _area(boxes[p[1]]))
            boxes[i] = _merge(boxes[i], boxes.pop(j))
            changed = True
    if sum(_area(b) for b in boxes) >= FOCUS_MAX_SHARE * H * W:
        return None
    return sorted(boxes)


ALIGN_MAX_SHIFT = 0.03    # 1.2.8, window_alignment: at most this share of the working width ...
ALIGN_MIN_CC = 0.5        # the match (ECC correlation) under which the windows are left as they are
ALIGN_MIN_PIXELS = 400    # region pixels at the working size, at least, to measure on


def window_alignment(prev: list, new: list, regions: list) -> tuple[np.ndarray | None, dict]:
    """1.2.8: the shift that lines a new (independent) window up with the previous one.

    prev, new: the two windows' decoded frames for the SAME source frames (the overlap), (h, w, 3) at the
    working size; regions: (h, w) bool, where the fill acts. Each frame pair is matched on its luminance
    inside the region (cv2.findTransformECC, MOTION_TRANSLATION); the median of the pairs is the window's.
    A shift only: on 09V's GPU check (21 Nov 2026) a fitted turn of 0.08-0.17 degrees, about the frame's
    corner and led by the clouds, moved the door's horizon by a pixel where the windows had agreed.
    -> (2 x 3 float32 for cv2.warpAffine(new, M, ..., flags=INTER_LINEAR | WARP_INVERSE_MAP), or None
    when nothing is moved; a report for genfill.json)."""
    import cv2
    found, ccs = [], []
    for p, n, r in zip(prev, new, regions):
        m = cv2.erode(np.asarray(r, np.uint8), np.ones((5, 5), np.uint8))
        if int(m.sum()) < ALIGN_MIN_PIXELS:
            continue
        a = cv2.GaussianBlur(np.asarray(p, np.float32).mean(-1), (0, 0), 1.0)
        b = cv2.GaussianBlur(np.asarray(n, np.float32).mean(-1), (0, 0), 1.0)
        warp = np.eye(2, 3, dtype=np.float32)
        try:
            cc, warp = cv2.findTransformECC(a, b, warp, cv2.MOTION_TRANSLATION,
                                            (cv2.TERM_CRITERIA_EPS | cv2.TERM_CRITERIA_COUNT, 100, 1e-5), m, 5)
        except cv2.error:
            continue
        found.append((float(warp[0, 2]), float(warp[1, 2])))
        ccs.append(float(cc))
    if not found:
        return None, {'aligned': False, 'reason': 'nothing to measure on'}
    tx, ty = (float(v) for v in np.median(np.array(found), 0))
    cc = float(np.median(ccs))
    w = prev[0].shape[1]
    rep = {'dx_px': round(tx, 3), 'dy_px': round(ty, 3), 'cc': round(cc, 3), 'pairs': len(found)}
    if cc < ALIGN_MIN_CC:
        return None, {'aligned': False, 'reason': 'no match', **rep}
    if max(abs(tx), abs(ty)) > ALIGN_MAX_SHIFT * w:
        return None, {'aligned': False, 'reason': 'too far to be a slip', **rep}
    return np.array([[1.0, 0.0, tx], [0.0, 1.0, ty]], np.float32), {'aligned': True, **rep}


def follow_frames(carry: dict, start: int, new: int, lane: int) -> int:
    """1.2.9: how many of a window's first frames the previous window drew (held in carry for the
    crossfade), counted from the window's start, as whole latent frames of the VAE (frame 0 alone, then
    groups of 4): 0, 1, 5, 9, 13, ... An overlap of 8 gives 5 (latent frames 0-1); 16 gives 13."""
    m = 0
    while start + m < new and lane in carry.get(start + m, {}):
        m += 1
    return 0 if m == 0 else 1 + 4 * ((m - 1) // 4)


def follow_latents(model, carry: dict, start: int, new: int, lane: int):
    """1.2.9: the previous window's picture of this window's first frames, as the model's normalised
    latents (1, 16, k, h, w) for model.denoise(known=...); None when the two windows share no frame.
    The VAE is causal: latent frame j depends on pixel frames up to 4j alone, so encoding just these
    frames gives the window's first k latent frames exactly."""
    import torch
    n = follow_frames(carry, start, new, lane)
    if n == 0:
        return None
    vid = np.stack([carry[start + j][lane] for j in range(n)]).astype(np.float32)
    return model.encode_pixels(torch.from_numpy(vid).permute(3, 0, 1, 2)[None])


def align_frames(frames: np.ndarray, warp: np.ndarray) -> np.ndarray:
    """(n, h, w, 3) -> the same, each frame moved by window_alignment's warp."""
    import cv2
    h, w = frames.shape[1:3]
    return np.stack([cv2.warpAffine(np.ascontiguousarray(f, np.float32), warp, (w, h),
                                    flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP, borderMode=cv2.BORDER_REFLECT)
                     for f in frames]).astype(np.float32)


def list_frames(master: Path, pattern: str = '*.exr') -> list[Path]:
    """The master's EXR frames; `pattern` (fnmatch) picks one render's frames
    in a folder that holds others too (the app's Nuke-style Write, 29 Oct 2026)."""
    import fnmatch
    if master.is_file():
        return [master]
    frames = sorted(p for p in master.iterdir() if p.suffix.lower() == '.exr' and not p.name.startswith('.')
                    and not p.name.lower().endswith('.mattes.exr')   # RUDRA 1.1: a master's mattes are not frames
                    and fnmatch.fnmatch(p.name.lower(), pattern.lower()))
    if not frames:
        raise ValueError(f'{master}: no EXR frames')
    return frames


# -------------------------------------------------------------------------------- review
REVIEW_STOPS = 3.0        # the review pictures are 3 stops down, so the invented highlights show
REVIEW_SIDE = 960
TEMPORAL_FLAG = 0.25      # stops of frame-to-frame change the fill adds beyond the master's own
FALLBACKS = ('none', 'spikes', 'regions')   # RUDRA 1.1: what a flickering fill falls back to (fill_master); 1.3.1 regions
REGION_GAP_PX = 8         # 1.3.1: fill areas closer than this are one region (a lamp and its glints)


def _over(temporal) -> bool:
    return bool(temporal is not None and temporal > TEMPORAL_FLAG)


def review_picture(view, ap1: np.ndarray, side: int = REVIEW_SIDE) -> np.ndarray:
    """An 8-bit RGB picture of scene light 3 stops down through the master's SDR view."""
    import cv2
    h, w = ap1.shape[:2]
    s = min(1.0, side / float(max(h, w)))
    small = cv2.resize(ap1, (max(1, int(w * s)), max(1, int(h * s))), interpolation=cv2.INTER_AREA) if s < 1 else ap1
    codes = np.clip(view.forward(small.astype(np.float32) * 2.0 ** -REVIEW_STOPS), 0, 1)
    return np.rint(codes * 255).astype(np.uint8)


def write_review(out: Path, name: str, view, master_ap1: np.ndarray, fill_ap1: np.ndarray, alpha: np.ndarray):
    """review/<frame>.a.png (master), .b.png (fill), .mask.png (rudra.generated), for the app's A/B."""
    import cv2
    d = out / 'review'
    d.mkdir(exist_ok=True)
    stem = Path(name).stem
    a, b = review_picture(view, master_ap1), review_picture(view, fill_ap1)
    m = cv2.resize(np.clip(alpha, 0, 1).astype(np.float32), (a.shape[1], a.shape[0]), interpolation=cv2.INTER_AREA)
    for suffix, img in (('a', a), ('b', b)):
        cv2.imwrite(str(d / f'{stem}.{suffix}.png'), img[:, :, ::-1])
    cv2.imwrite(str(d / f'{stem}.mask.png'), np.rint(m * 255).astype(np.uint8))


def temporal_excess(prev, cur) -> float | None:
    """Stops of change between this frame and the last on the pixels the fill touched, beyond the
    master's own change there (a flicker the fill added). prev/cur: (master_ap1, fill_ap1, alpha), small."""
    if prev is None:
        return None
    sel = (cur[2] > 0) | (prev[2] > 0)
    if not sel.any() or prev[0].shape != cur[0].shape:
        return None
    lum = lambda x: np.log2(np.maximum(x @ np.array([0.2722, 0.6741, 0.0537], np.float32), 1e-4))
    d_fill = np.abs(lum(cur[1]) - lum(prev[1]))[sel].mean()
    d_master = np.abs(lum(cur[0]) - lum(prev[0]))[sel].mean()
    return float(max(0.0, d_fill - d_master))


def fill_regions(alpha: np.ndarray, gap: int = REGION_GAP_PX) -> tuple[np.ndarray, int]:
    """1.3.1: the frame's fill split into regions: connected areas of alpha > 0, areas within `gap` pixels
    joined. Returns (labels, count): labels 0 outside the fill, 1..count inside (int32, the frame's size)."""
    import cv2
    on = (alpha > 0).astype(np.uint8)
    if not on.any():
        return np.zeros(alpha.shape, np.int32), 0
    grown = cv2.dilate(on, np.ones((2 * gap + 1, 2 * gap + 1), np.uint8)) if gap > 0 else on
    n, labels = cv2.connectedComponents(grown, connectivity=8)
    labels = np.where(on > 0, labels, 0).astype(np.int32)
    return labels, int(n - 1)


def shrink_labels(labels: np.ndarray, shape: tuple[int, int]) -> np.ndarray:
    """Nearest-neighbour labels at `shape` (the size small() gives), pixel centres as cv2 INTER_NEAREST."""
    h, w = labels.shape
    ys = np.minimum((np.arange(shape[0]) * h) // shape[0], h - 1)
    xs = np.minimum((np.arange(shape[1]) * w) // shape[1], w - 1)
    return labels[np.ix_(ys, xs)]


def region_excess(prev, cur, labels_small: np.ndarray, count: int) -> np.ndarray:
    """temporal_excess per region (NaN where a region has no pixels at this size, or there is no prev)."""
    out = np.full(count + 1, np.nan)
    if prev is None or prev[0].shape != cur[0].shape or labels_small.shape != cur[0].shape[:2]:
        return out
    lum = lambda x: np.log2(np.maximum(x @ np.array([0.2722, 0.6741, 0.0537], np.float32), 1e-4))
    d_fill = np.abs(lum(cur[1]) - lum(prev[1]))
    d_master = np.abs(lum(cur[0]) - lum(prev[0]))
    touched = (cur[2] > 0) | (prev[2] > 0)
    for k in range(1, count + 1):
        sel = touched & (labels_small == k)
        if sel.any():
            out[k] = max(0.0, float(d_fill[sel].mean() - d_master[sel].mean()))
    return out


def flickering_regions(prev, cur, nxt, labels: np.ndarray, count: int) -> list[int]:
    """1.3.1: the regions of `cur` whose fill jumps more than TEMPORAL_FLAG stops beyond the master's own
    change both into this frame and out of it (fallback 'spikes', one region at a time)."""
    if count == 0 or prev is None or nxt is None:
        return []
    ls = shrink_labels(labels, cur[0].shape[:2])
    into, out_of = region_excess(prev, cur, ls, count), region_excess(cur, nxt, ls, count)
    return [k for k in range(1, count + 1) if into[k] > TEMPORAL_FLAG and out_of[k] > TEMPORAL_FLAG]


def revert_regions(master: np.ndarray, out: np.ndarray, alpha: np.ndarray, labels: np.ndarray,
                   bad: list[int]) -> tuple[np.ndarray, np.ndarray]:
    """Those regions back to the master, bit for bit (and out of rudra.generated); every other fill kept.
    A region holds all of its fill (alpha falls to 0 at its edge), so no seam is left."""
    if not bad:
        return out, alpha
    r = np.isin(labels, bad)
    out, alpha = out.copy(), alpha.copy()
    out[r] = master[r]
    alpha[r] = 0.0
    return out, alpha


FLICKER_LIMIT_EV = 0.10   # 1.3.1: the shot check's T limit, now measured on every fill for the QC report
FLICKER_CLIP_CODE = 250   # still clipped pixels: the source's largest code at least this ...
FLICKER_STILL_CODES = 2   # ... and moving at most this many codes since the frame before


class FlickerMeter:
    """1.3.1: flicker inside the fill, as the shot check measures it (gate T, shot_gates.py): over the pixels
    the source clips and holds still, the frame-to-frame change of the written picture's log2 luminance, its
    median and 95th percentile in stops (limit FLICKER_LIMIT_EV). A histogram, so a long 4K shot costs no memory."""
    BINS = np.linspace(0.0, 4.0, 4001)
    LUMA = np.array([0.2722287168, 0.6740817658, 0.0536895174], np.float32)

    def __init__(self):
        self.hist = np.zeros(len(self.BINS) - 1, np.int64)
        self.prev = None

    def add(self, codes: np.ndarray, picture_ap1: np.ndarray) -> None:
        y = picture_ap1.astype(np.float32) @ self.LUMA
        top = codes.max(-1)
        if self.prev is not None and self.prev[0].shape == codes.shape:
            pc, py = self.prev
            still = ((top >= FLICKER_CLIP_CODE) & (np.abs(codes.astype(np.int16) - pc.astype(np.int16)).max(-1) <= FLICKER_STILL_CODES)
                     & (y > 0) & (py > 0))
            if still.any():
                d = np.abs(np.log2(y[still]) - np.log2(py[still]))
                self.hist += np.histogram(np.minimum(d, self.BINS[-1] - 1e-6), self.BINS)[0]
        self.prev = (codes, y)

    def quantile(self, q: float) -> float | None:
        n = int(self.hist.sum())
        if n == 0:
            return None
        k = int(np.searchsorted(np.cumsum(self.hist), q * n))
        return float(self.BINS[min(k + 1, len(self.BINS) - 1)])

    def report(self) -> dict:
        p95 = self.quantile(0.95)
        return {'fill_flicker_median_ev': self.quantile(0.5), 'fill_flicker_p95_ev': p95,
                'fill_flicker_limit_ev': FLICKER_LIMIT_EV, 'fill_flicker_pixels': int(self.hist.sum()),
                'fill_flicker_pass': None if p95 is None else bool(p95 <= FLICKER_LIMIT_EV)}


def small(x: np.ndarray, side: int = 256) -> np.ndarray:
    import cv2
    h, w = x.shape[:2]
    s = min(1.0, side / float(max(h, w)))
    return cv2.resize(x, (max(1, int(w * s)), max(1, int(h * s))), interpolation=cv2.INTER_AREA) if s < 1 else x


# ----------------------------------------------------------------------------------- run
class Stopped(Exception):
    """The app asked to stop (a 'cancel' line on stdin)."""


def watch_stdin(flag: threading.Event):
    """The app's 'cancel' line on stdin sets the flag; the fill stops at the next step."""
    def run():
        for line in sys.stdin:
            if line.strip() == 'cancel':
                flag.set()
                return
    threading.Thread(target=run, daemon=True).start()


class Emitter:
    def __init__(self, json_lines: bool):
        self.json = json_lines

    def __call__(self, **o):
        if self.json:
            sys.stdout.write(json.dumps(o) + '\n'); sys.stdout.flush()
        elif o.get('event') in ('ready', 'done', 'error') or o.get('event') == 'frame':
            print({k: v for k, v in o.items() if k != 'event'} | {'_': o.get('event')}, flush=True)


class _Finisher:
    """1.5 (v6 speed, 1 Dec 2026): window k's per-frame finish (composite, fallbacks, settle, meters) on one worker
    thread while the GPU draws window k+1. At most one window in flight and its frames in order, so the output is
    the serial run's bit for bit (tests/test_genfill_run.py). threaded False: each window finished on the spot."""

    def __init__(self, fn, threaded: bool):
        self.fn, self.fut = fn, None
        self.pool = ThreadPoolExecutor(1, thread_name_prefix='rudra-finish') if threaded else None

    def _run(self, jobs):
        for j in jobs:
            self.fn(*j)

    def submit(self, jobs):
        self.wait()                                  # the previous window first: frames stay in order
        if self.pool is None:
            self._run(jobs)
        else:
            self.fut = self.pool.submit(self._run, jobs)

    def wait(self):
        f, self.fut = self.fut, None
        if f is not None:
            f.result()

    def close(self, swallow: bool = False):
        try:
            self.wait()
        except BaseException:                        # noqa: BLE001 - an error already on its way wins
            if not swallow:
                raise
        finally:
            if self.pool is not None:
                self.pool.shutdown(wait=True)


class _Writer:
    """1.5 (v6 speed): each frame's EXR and review pictures written on one worker thread, in order, at most
    `depth` frames behind; the frame's 'frame' event goes out once its files are on disk. threaded False: at once."""

    def __init__(self, threaded: bool, depth: int = 4):
        self.pool = ThreadPoolExecutor(1, thread_name_prefix='rudra-write') if threaded else None
        self.depth, self.q = depth, deque()

    def __call__(self, fn):
        if self.pool is None:
            fn()
            return
        while len(self.q) >= self.depth:
            self.q.popleft().result()
        self.q.append(self.pool.submit(fn))

    def close(self, swallow: bool = False):
        try:
            while self.q:
                self.q.popleft().result()
        except BaseException:                        # noqa: BLE001
            if not swallow:
                raise
        finally:
            if self.pool is not None:
                self.pool.shutdown(wait=True)



def _cut_thumb(codes: np.ndarray) -> np.ndarray:
    """A frame's 8-bit codes as 16 x 9 block means of their luma (the cut test's picture)."""
    y = codes.astype(np.float32) @ np.array([0.2126, 0.7152, 0.0722], np.float32)
    h, w = y.shape
    ys, xs = np.linspace(0, h, 10).astype(int), np.linspace(0, w, 17).astype(int)
    return np.array([[y[ys[r]:max(ys[r + 1], ys[r] + 1), xs[c]:max(xs[c + 1], xs[c] + 1)].mean() for c in range(16)]
                     for r in range(9)], np.float32)


def is_cut(a: np.ndarray, b: np.ndarray) -> bool:
    """11 Dec 2026 (audit M3): a cut between two frames' thumbnails, as the native motion clean decides it
    (motion_clean_cut): the block means stop correlating (below 0.4), or, with a flat frame on either side (a fade to
    black), the level jumps by more than 30 codes. A fade, a pan or a flash that keeps the layout is not a cut."""
    va, vb = float(a.var()), float(b.var())
    if va < 1.0 or vb < 1.0:
        return abs(float(a.mean()) - float(b.mean())) > 30.0
    c = float(np.mean((a - a.mean()) * (b - b.mean())) / np.sqrt(va * vb))
    return c < 0.4


def reflection_mask(fr):
    """The native master owns both support and strength, including an empty mask."""
    import cv2
    if fr['header'].get('rudra:reflectionFill') != 'unresolved-v1':
        raise ValueError('Missing or unknown reflection mask version')
    path = fr['path'].with_suffix('.reflection.png')
    if path.is_file() and path.stat().st_size:
        mask = cv2.imdecode(np.fromfile(path, dtype=np.uint8), cv2.IMREAD_UNCHANGED)
        if mask is not None and mask.dtype == np.uint8 and mask.shape == fr['ap1'].shape[:2]:
            return mask.astype(np.float32) / 255
    raise ValueError(f'Missing or invalid reflection mask for {path}')


def reflection_detail(master, proposal, weight):
    """Transfer bounded texture only. Keep the native colour and avoid relighting glare."""
    import cv2
    y = proposal @ np.array([.2722287, .6740818, .0536895], np.float32)
    valid = (weight > 0) & np.isfinite(y) & (y > 1e-6)
    alpha = np.where(valid, weight, 0).astype(np.float32)
    log_y = np.log2(np.where(valid, y, 1))
    def blur(x):
        return cv2.GaussianBlur(x, (0, 0), 3)
    low = blur(log_y * alpha) / np.maximum(blur(alpha), 1e-8)
    gain = np.exp2(np.clip(log_y - low, -.5, .5) * alpha)
    return master * gain[..., None], alpha


def fill_master(master: Path, out: Path, model, view, s, ms: MaskSettings, window=33, overlap=8,
                max_area=832 * 480, emit=None, cancel=None, pattern='*.exr', brightness=None,
                region=None, fallback: str = 'none', focus: str = 'frame', rerender: Rerender | None = None,
                save_raw: Path | None = None, settle_alpha: float = 0.0, keep_master_layer: bool = False,
                preroll: int = 0, pipeline: bool = True) -> dict:
    """brightness: a brightness.BrightnessSettings for the v3 split (shape from the model, brightness
    from the estimator plus the artist's offset); None keeps the model's own brightness (v1-v2).
    region: a rudra.delivery.region.ReconstructionRegion (RUDRA 1.1). On, the fill (and its prompts)
    acts only inside it: the model's fill regions are cut to it and the blend weight is scaled by it,
    so every pixel outside is the master's, bit for bit. None or off: unchanged.
    fallback (RUDRA 1.1 priority 5): 'regions' (1.3.1) does what 'spikes' does one fill region at a time
    (fill_regions: a lamp, an arc, a window), so a flickering arc goes back to the master and the steady
    lamps in the same frame keep their fill. 'spikes' writes the master's own frame (no fill) for a frame whose
    fill jumps more than TEMPORAL_FLAG stops beyond the master's own change both INTO it and OUT of it
    (a one-frame flicker; a fill appearing or ending jumps on one side only and is kept). 'none' keeps
    every fill (v3). Either way a fill that is not finite falls back. Each frame is written once the
    next shows whether it spiked; every fallback is in genfill.json ('fell_back').
    focus (7 Nov 2026): 'frame' (v3) gives the model the whole frame at max_area; 'region' gives it
    only the box around everything the shot fills (focus_box), so the same max_area spends its
    pixels where the fill is: a sky in a door a third of the frame wide is drawn at about twice the
    detail. One box for the whole shot (a first pass over the masks), so the fill stays one moving
    picture; outside the box nothing is generated and every pixel stays the master's.
    'areas' (8 Nov 2026): one box per group of areas (focus_boxes), each drawn on its own, so far-apart
    highlights in a 4K frame are each drawn at up to the working size; one model run per box and window.
    pipeline (1.5, v6 speed): each window's per-frame finish runs on a worker thread while the GPU draws the next
    window, and the EXR and review writes on another (_Finisher, _Writer); the output is the serial run's, bit for
    bit. False (--serial): everything on this thread, as before 1.5."""
    if fallback not in FALLBACKS:
        raise ValueError(f'fallback must be one of {", ".join(FALLBACKS)}')
    if focus not in FOCUS:
        raise ValueError(f'focus must be one of {", ".join(FOCUS)}')
    from rudra.delivery.region import fill_region_weight
    recon_region = region      # `region` is reused below for each frame's fill mask
    import cv2
    import torch
    emit_raw = emit or (lambda **o: None)
    emit_lock = threading.Lock()

    def emit(**o):                                   # 1.5: events come from up to three threads
        with emit_lock:
            emit_raw(**o)
    frames = list_frames(master, pattern)
    # 1.5 (v6): a mirrored pre-roll. Frame 1 was the weakest on every shot (the window starts on it, the VAE's
    # causal first frame); with `preroll` P the fill first sees frames P..1 of the shot reversed, so the shot's
    # frame 1 is not a window's first. Those P frames are drawn and finished (the finish's state warms up on them)
    # but never written, measured or reported: everything after reads the shot's own frames only.
    n_real = len(frames)
    P = max(0, min(int(preroll), n_real - 1))
    order = list(range(P, 0, -1)) + list(range(n_real))
    frames = [frames[j] for j in order]
    out.mkdir(parents=True, exist_ok=False)
    if save_raw is not None:                     # 1.3: the fill before the finish (--save-raw)
        save_raw = Path(save_raw)
        save_raw.mkdir(parents=True, exist_ok=True)
    first = read_frame(frames[0])
    reflection_fill = 'rudra:reflectionFill' in first['header']
    if reflection_fill:
        focus = 'frame'  # source highlight boxes can miss the reflection entirely
    H, W = first['ap1'].shape[:2]
    region_on = recon_region is not None and recon_region.enabled
    # v4: the source's codes, the matching condition, the whole mask blended plainly, the model's own level.
    source_codes = None
    if rerender is not None:
        if rerender.condition not in Rerender.CONDITIONS:
            raise ValueError(f'condition must be one of {", ".join(Rerender.CONDITIONS)}')
        source_codes = SourceCodes(Path(rerender.source), n_real, (H, W), rerender.start)
        ms = MaskSettings(**{**asdict(ms), 'blend_high': ms.tau_high, 'blend_low': ms.tau_low, 'max_gain_stops': 0.0,
                                     'min_core': 0.0})   # v4 blends its whole mask, specks too
        brightness = None
        if rerender.hue not in RERENDER_HUES:
            raise ValueError(f'hue must be one of {", ".join(RERENDER_HUES)}')
        if rerender.level < 0 or not 0.0 <= rerender.smooth < 1.0 or not 0.0 <= rerender.colour <= 1.0:
            raise ValueError('level must be >= 0, smooth in [0, 1) and colour in [0, 1]')
        if not (math.isfinite(rerender.follow) and 0.0 <= rerender.follow <= 1.0):
            raise ValueError('follow must be in [0, 1]')
        if not (math.isfinite(rerender.blend_still) and 0.0 <= rerender.blend_still < 1.0):
            raise ValueError('blend_still must be in [0, 1)')
        if not (math.isfinite(rerender.hold_calm) and 0.0 <= rerender.hold_calm < 1.0):
            raise ValueError('hold_calm must be in [0, 1)')
        if not (0 <= rerender.from_code <= 255 and 0 <= rerender.full_code <= 255) or (
                rerender.from_code > 0 and rerender.full_code > 0 and rerender.full_code <= rerender.from_code):
            raise ValueError('from_code and full_code must be 0..255, full_code above from_code')
    finish_state: dict = {}                          # v4 finish: the previous frame's fill
    finish_white = 1.0
    if rerender is not None and rerender.level > 0:  # the shot's SDR white: up to 9 frames along it
        picks = sorted({int(k) for k in np.linspace(0, len(frames) - 1, min(9, len(frames)))})
        seen = [white_scale((first if k == 0 else read_frame(frames[k]))['ap1'], source_codes[order[k]]) for k in picks]
        seen = [x for x in seen if x]
        finish_white = float(np.median(seen)) if seen else 1.0
    codes_of = (lambda i, fr: source_codes[order[i]]) if source_codes is not None else \
        (lambda i, fr: np.rint(np.clip(view.forward(fr['ap1']), 0, 1) * 255).astype(np.uint8))
    box, boxes, inside, outside_share = None, None, None, 0.0
    if focus in ('region', 'areas'):      # a first pass: the masks the fill will use, OR-ed over the shot
        pre, union = TemporalMask(ms), np.zeros((H, W), bool)
        for k, f in enumerate(frames):
            if cancel and cancel():
                break
            fr0 = first if k == 0 else read_frame(f)
            c0 = codes_of(k, fr0)
            hi, lo = pre(c0)
            m0 = hi | lo
            if region_on:
                m0 &= fill_region_weight(c0, recon_region) > 0
            union |= m0
            emit(event='focus', index=k + 1, of=len(frames))
        if focus == 'region':
            box = focus_box(union, extra=ms.feather)
            boxes = [box] if box else None
        else:
            boxes = focus_boxes(union, extra=ms.feather)
        if boxes:
            inside = np.zeros((H, W), bool)
            for b in boxes:
                inside[b[0]:b[1], b[2]:b[3]] = True
            outside_share = float((union & ~inside).sum()) / max(1.0, float(union.sum()))
    # One lane per box the model draws (the whole frame when there is none); each has its own working
    # size and its own kept frames from the previous window.
    lanes = []
    for b in (boxes or [(0, H, 0, W)]):
        lh, lw = working_size(b[1] - b[0], b[3] - b[2], max_area, model.multiple)
        lanes.append({'box': b, 'crop': (slice(b[0], b[1]), slice(b[2], b[3])), 'h': lh, 'w': lw, 'gen_work': {}})
    y0, y1, x0, x1 = lanes[0]['box']
    h, w = lanes[0]['h'], lanes[0]['w']
    plan = plan_windows(len(frames), window, overlap, full_last=bool(rerender is not None and rerender.full_last))
    tmask = TemporalMask(ms)
    prev_b = None
    masks: dict[int, tuple[np.ndarray, np.ndarray]] = {}
    rweights: dict[int, np.ndarray] = {}             # the reconstruction region's weight, per frame (when on)
    t0 = time.time()
    # 1.5 (1 Dec 2026): where a fill's time goes (the steps test: about 10 s a frame after the model on 04)
    tm = {k: 0.0 for k in ('read', 'codes_masks', 'model_input', 'model', 'composite', 'fallback', 'settle',
                           'write_exr', 'meters', 'review')}

    def _lap(key, since):
        now = time.time()
        tm[key] += now - since
        return now
    pending = None                                   # RUDRA 1.1: the frame waiting for the next one
    flicker = FlickerMeter()                         # 1.3.1: flicker inside the fill, for the QC report
    from rudra.genfill.stripes import StripeMeter
    stripes = StripeMeter()                          # 1.5: horizontal stripes inside the fill, for the QC report
    settler = None                                   # 1.5: the blend weight settled where the source holds still
    if settle_alpha > 0 and not reflection_fill:
        from rudra.genfill.settle import AlphaSettle
        settler = AlphaSettle(settle_alpha)

    def commit(e, spike_reason, nxt_small=None):
        """Write one frame: its fill, or the master's own frame when it falls back (whole, or per region)."""
        if e['i'] < P:                               # the mirrored pre-roll: drawn, never written
            return
        fr, out_ap1, alpha = e['fr'], e['out'], e['alpha']
        reason = e['reason'] or spike_reason
        regions_back, regions_n = 0, 0
        tc = time.time()
        if reason and alpha.any():
            out_ap1, alpha = fr['ap1'], np.zeros_like(alpha)
        elif fallback == 'regions' and alpha.any():
            labels, regions_n = fill_regions(alpha)
            bad = flickering_regions(e.get('prev_small'), e.get('small'), nxt_small, labels, regions_n)
            if bad and len(bad) == regions_n:
                out_ap1, alpha, reason = fr['ap1'], np.zeros_like(alpha), 'flicker'
            elif bad:                                # some regions back, the rest of the frame keeps its fill
                out_ap1, alpha = revert_regions(fr['ap1'], out_ap1, alpha, labels, bad)
                stats['fallback_regions'] = stats.get('fallback_regions', 0) + len(bad)
            regions_back = len(bad)
            stats['fill_regions'] = stats.get('fill_regions', 0) + regions_n
        tc = _lap('fallback', tc)
        if settler is not None and not reflection_fill:  # 1.5 (Step 6): after the fallbacks, in frame order
            # The R contract kept on the settled weight (r_safe_blend); not for the region re-render, which
            # changes the SDR view on purpose.
            out_ap1, alpha = settler.apply(e.get('codes'), fr['ap1'], out_ap1, alpha,
                                           view=view if rerender is None else None)
        tc = _lap('settle', tc)
        name = frames[e['i']].name
        gen_frac = float((alpha > 0).mean())
        temporal = e['temporal']

        # Each writer owns its frame's counts until the queue drains.
        counts = dict(name=name, generated_fraction=gen_frac, temporal_excess_stops=temporal,
                      flagged=_over(temporal), fell_back=reason, regions=regions_n, regions_fell_back=regions_back)

        def write(fr=fr, out_ap1=out_ap1, alpha=alpha, name=name, hl=e['highlight'], index=e['i'] + 1 - P,
                  gen_frac=gen_frac, temporal=temporal, reason=reason):
            tw = time.time()
            changed = write_frame(out / name, fr, out_ap1, alpha, attrs, highlight=hl, keep_master_layer=keep_master_layer)
            counts.update(changed_pixels=changed, changed_fraction=changed / float(H * W))
            tw = _lap('write_exr', tw)
            write_review(out, name, view, fr['ap1'], out_ap1, alpha)
            _lap('review', tw)
            emit(event='frame', index=index, of=n_real, file=str(out / name), generated_fraction=gen_frac, changed_fraction=counts['changed_fraction'],
                 temporal_excess_stops=temporal, fell_back=reason, seconds=round(time.time() - t0, 1))
        writer(write)
        tc = time.time()
        if e.get('codes') is not None:
            flicker.add(e['codes'], out_ap1)              # 1.3.1: the picture as written, fallbacks included
        stripes.add(e['i'] - P, out_ap1, alpha, last=e['i'] == len(frames) - 1)   # 1.5: the picture as written
        tc = _lap('meters', tc)
        per_frame.append(counts)
        stats['generated_pixels'] += int((alpha > 0).sum())
        stats['region_pixels'] += e['region_px']

    stats = {'frames': n_real, 'preroll': P, 'windows': len(plan), 'generated_pixels': 0, 'region_pixels': 0,
             'windows_generated': 0, 'working_size': [h, w], 'size': [H, W],
             'focus': {'mode': focus, 'box': [y0, y1, x0, x1] if box else None,
                       'mask_outside_box': round(outside_share, 4),   # left to the master (specks far away)
                       # the model's pixels per frame pixel, against the whole frame at the same max_area
                       'detail_gain': round((w / float(x1 - x0)) / (working_size(H, W, max_area, model.multiple)[1] / float(W)), 3)}}
    if rerender is not None and rerender.level > 0:
        stats['rerender_white'] = round(finish_white, 4)
    if focus == 'areas':
        base_gain = working_size(H, W, max_area, model.multiple)[1] / float(W)
        stats['focus']['box'] = None
        stats['focus']['boxes'] = [{'box': list(L['box']), 'working_size': [L['h'], L['w']],
                                    'detail_gain': round((L['w'] / float(L['box'][3] - L['box'][2])) / base_gain, 3)}
                                   for L in lanes] if boxes else []
        stats['focus']['detail_gain'] = min(b['detail_gain'] for b in stats['focus']['boxes']) if boxes else 1.0
    per_frame = []          # the review: each frame's generated share and the flicker the fill adds
    prev_small = None
    bid = None if brightness is None else {**brightness.identity, 'offset': brightness.offset,
                                           'shape_gain': brightness.shape_gain, 'ema': brightness.ema}
    contract = ('region re-render (v4): inside the mask the SDR codes are NOT kept (plain_blend); outside it every pixel is the master\'s, bit-identical'
                if rerender is not None else 'no 8-bit code of the master SDR view changed (r_safe_blend); untouched pixels bit-identical')
    if reflection_fill:
        contract = 'Experimental AI reflection detail within unresolved mask only, up to half a stop. Generated texture is synthetic.'
    attrs = {'rudra:genfill': json.dumps({'model': model.identity, 'settings': asdict(s), 'mask': asdict(ms), 'brightness': bid,
                                          **({'region': asdict(recon_region)} if region_on else {}),
                                          **({'rerender': asdict(rerender), 'contract': contract} if rerender is not None else {})})}
    # Independent windows (13 Nov 2026): a chained window takes the previous window's generated frames as
    # its context, and the model built on its own detail window after window (09V: structure 0.053-0.064
    # over frames 0-32, 0.101 at 48; water's raw detail 0.04 in the first window, 0.148 by frame 96).
    # Independent, every window starts from the source alone; the frames two windows share are held back
    # (carry) and crossfaded, the later window's share rising across the overlap.
    indep = rerender is not None and rerender.independent
    carry: dict[int, dict] = {}
    def finish_frame(i, dk, fr, code_i, hl, rw_i):
        """One frame's finish, in frame order (on the finisher's thread when pipelined): the fill composited
        into the master, then the frame before it committed now that this one shows whether it spiked."""
        nonlocal prev_b, prev_small, pending
        need = bool(dk)
        tw = time.time()
        region = hl[0] | hl[1]
        if need and region.any():
            fill_lin = fr['ap1'].astype(np.float32).copy()   # outside every box the master itself
            for li, dki in dk.items():
                L = lanes[li]
                (a0, a1, b0, b1), lcrop = L['box'], L['crop']
                part = cv2.resize(dki, (b1 - b0, a1 - a0), interpolation=cv2.INTER_CUBIC)
                fill_lin[lcrop] = encoding.decode(part.astype(np.float32)).astype(np.float32)
            if brightness is not None:                         # v3: shape from the model, brightness from the estimator
                from .brightness import compose, excess_map
                b_map, lab = excess_map(code_i, fr['ap1'], brightness.estimator, brightness.offset)
                if prev_b is not None and prev_b.shape == b_map.shape and brightness.ema > 0:
                    both = np.isfinite(b_map) & np.isfinite(prev_b)
                    b_map[both] = brightness.ema * prev_b[both] + (1 - brightness.ema) * b_map[both]
                prev_b = b_map
                fill_lin = compose(fr['ap1'], fill_lin, b_map, lab, brightness.shape_gain)
            if ms.max_gain_stops > 0:                         # v2: never more than N stops over the master
                lum = lambda x: np.maximum(x @ np.array([.2722287168, .6740817658, .0536895174], np.float32), 1e-6)
                lim = lum(fr['ap1']) * np.float32(2.0 ** ms.max_gain_stops)
                yf = lum(fill_lin)
                fill_lin = fill_lin * np.where(yf > lim, lim / yf, 1.0)[..., None].astype(np.float32)
            core = blend_core(code_i, ms) & region          # v1.1: only where the source knows nothing
            weight = feather(core, ms.feather) if ms.feather > 0 else core.astype(np.float32)
            if region_on:                                     # RUDRA 1.1: only inside the region
                weight = (weight * rw_i).astype(np.float32)
            if reflection_fill:
                out_ap1, alpha = reflection_detail(fr['ap1'], fill_lin, rw_i)
            elif rerender is not None:                        # v4: the whole mask, the codes inside it not kept
                # The dilated, feathered mask reaches dark pixels beside the region (a figure against
                # the sky): the weight follows the source's codes, a ramp of 8 below tau_high.
                top = code_i.max(-1).astype(np.float32)
                ramp = np.clip((top - (ms.tau_high - 8)) / 8.0, 0.0, 1.0)
                w_plain = (weight * ramp * ramp * (3 - 2 * ramp)).astype(np.float32)
                if rerender.level > 0:                     # only where the source is near white in every channel
                    w_plain = (w_plain * neutral_weight(code_i)).astype(np.float32)
                if rerender.keep_detail:                   # 1.2.7: a grating, a railing, a lamp keep their picture
                    w_plain = (w_plain * detail_keep_weight(code_i, ms.tau_high)).astype(np.float32)
                if save_raw is not None and i >= P:        # 1.3: the fill before the finish, for finishes tried offline
                    if not (save_raw / 'finish.json').exists():
                        (save_raw / 'finish.json').write_text(json.dumps({'white': float(finish_white), 'tau_high': int(ms.tau_high),
                                                                          'rerender': asdict(rerender)}, indent=1))
                    np.save(save_raw / f'{frames[i].stem}.fill.npy', fill_lin.astype(np.float16))
                    np.save(save_raw / f'{frames[i].stem}.weight.npy', w_plain.astype(np.float16))
                if (rerender.hue != 'model' or rerender.level > 0 or rerender.smooth > 0 or rerender.still > 0 or rerender.calm > 0
                        or rerender.steady > 1):
                    fill_lin = finish_rerender(fill_lin, fr['ap1'], condition_of(code_i, 'bt1886', view), code_i, w_plain,
                                               rerender.hue, rerender.colour, rerender.level, rerender.smooth,
                                               finish_white, ms.tau_high, finish_state, dip=rerender.dip, still=rerender.still,
                                               rise=rerender.rise, calm=rerender.calm, hold=rerender.hold_clipped,
                                               steady=rerender.steady, cap=rerender.cap_master, blend_still=rerender.blend_still,
                                               hold_calm=rerender.hold_calm, fast_low=rerender.fast_low,
                                               level_master=rerender.level_master, from_code=rerender.from_code,
                                               full_code=rerender.full_code, isolated_lights=rerender.isolated_lights)
                out_ap1, alpha = plain_blend(fr['ap1'], fill_lin, w_plain)
            else:
                out_ap1, alpha = r_safe_blend(fr['ap1'], fill_lin, weight, view)
        else:
            finish_state.pop('lights', None)
            out_ap1, alpha = fr['ap1'], np.zeros((H, W), np.float32)
        reason = None if np.isfinite(out_ap1).all() else 'non_finite'
        if reason:                                     # RUDRA 1.1: never write a broken fill
            out_ap1, alpha = fr['ap1'], np.zeros((H, W), np.float32)
        tw = _lap('composite', tw)
        cur_small = (small(fr['ap1']), small(out_ap1), small(alpha.astype(np.float32)))
        temporal = temporal_excess(prev_small, cur_small)   # measured along the fills as made
        prev_for_entry, prev_small = prev_small, cur_small
        entry = {'i': i, 'fr': fr, 'out': out_ap1, 'alpha': alpha, 'highlight': hl[0],
                 'region_px': int(region.sum()), 'temporal': temporal, 'reason': reason,
                 'small': cur_small, 'prev_small': prev_for_entry, 'codes': code_i}
        if pending is not None:
            spike = (fallback == 'spikes' and pending['alpha'].any() and _over(pending['temporal'])
                     and _over(temporal))
            commit(pending, 'flicker' if spike else None, nxt_small=cur_small)
        pending = entry

    finisher, writer = _Finisher(finish_frame, pipeline), _Writer(pipeline)
    cut_thumbs: dict = {}
    stats['pipeline'] = bool(pipeline)
    try:
        for wi, (start, new, end) in enumerate(plan):
            if cancel and cancel():
                stats['cancelled'] = True
                break
            idxs = list(range(start, end))
            tw = time.time()
            frs = {i: (first if i == 0 else read_frame(frames[i])) for i in idxs
                   if i >= new or any(i not in L['gen_work'] for L in lanes)}
            tw = _lap('read', tw)
            codes = {}
            for i in idxs:
                if i in frs:
                    if frs[i]['ap1'].shape[:2] != (H, W):
                        raise ValueError(f'{frames[i]}: size differs from the first frame')
                    if ('rudra:reflectionFill' in frs[i]['header']) != reflection_fill:
                        raise ValueError('Mixed reflection and ordinary AI fill masters')
                    codes[i] = codes_of(i, frs[i])
                    # 11 Dec 2026 (audit M3): one shot per fill. The windows, the mask and brightness averages, the
                    # settled weights and the re-render's held fill all run on from frame to frame; across a cut they
                    # carried the last shot into the next (a weight of 0.10 written as 0.70, 0.55, 0.44 ...).
                    if i not in cut_thumbs:
                        cut_thumbs[i] = _cut_thumb(codes[i])
                        if i - 1 in cut_thumbs and is_cut(cut_thumbs[i - 1], cut_thumbs[i]):
                            raise ValueError(f'{frames[i]}: the master cuts to another shot here (after {frames[i - 1]}); '
                                             'AI fill fills one shot at a time: give it each shot on its own')
                    if i not in masks:
                        if reflection_fill:
                            rw = reflection_mask(frs[i])
                            if region_on:
                                rw *= fill_region_weight(codes[i], recon_region)
                            rweights[i] = rw
                            hi, lo = rw > 0, np.zeros_like(rw, dtype=bool)
                        else:
                            hi, lo = tmask(codes[i])
                        if inside is not None:                # --focus region: nothing is drawn outside the box
                            hi, lo = hi & inside, lo & inside
                        if region_on and not reflection_fill:
                            rw = fill_region_weight(codes[i], recon_region)
                            rweights[i] = rw
                            hi, lo = hi & (rw > 0), lo & (rw > 0)
                        masks[i] = (hi, lo)
            tw = _lap('codes_masks', tw)
            n_pad = pad_len(len(idxs))
            padded = idxs + [idxs[-1]] * (n_pad - len(idxs))
            decs = {}                                        # lane -> decoded fill (n_pad, h, w, 3), encoded
            for li, L in enumerate(lanes):
                lcrop, lh, lw, lgen = L['crop'], L['h'], L['w'], L['gen_work']
                if not any(masks[i][0][lcrop].any() or masks[i][1][lcrop].any() for i in range(new, end)):
                    continue
                vid = np.zeros((n_pad, lh, lw, 3), np.float32)
                msk = np.zeros((n_pad, lh, lw), np.float32)
                for k, i in enumerate(padded):
                    if i < new and i in lgen and not indep:    # kept frame from the previous window
                        vid[k] = lgen[i]
                        continue
                    analytic = (frs[i]['ap1'] if reflection_fill else
                                condition_of(codes[i], rerender.condition if rerender else 'aces', view))
                    vid[k] = cv2.resize(encoding.encode(analytic[lcrop]).astype(np.float32), (lw, lh), interpolation=cv2.INTER_AREA)
                    region = (masks[i][0] | masks[i][1])[lcrop].astype(np.float32)
                    msk[k] = cv2.resize(region, (lw, lh), interpolation=cv2.INTER_AREA) > 0
                tw = _lap('model_input', tw)
                video = torch.from_numpy(vid).permute(3, 0, 1, 2)[None]
                mt = torch.from_numpy(msk)[None, None]
                regions = {}
                for key, j in (('highlight', 0), ('shadow', 1)):
                    r = np.zeros((n_pad, lh, lw), np.float32)
                    for k, i in enumerate(padded):
                        if indep or not (i < new and i in lgen):
                            r[k] = cv2.resize(masks[i][j][lcrop].astype(np.float32), (lw, lh), interpolation=cv2.INTER_AREA) > 0
                    regions[key] = torch.from_numpy(r)[None, None]

                def step(a, b, li=li):
                    if cancel and cancel():
                        raise Stopped()
                    # one bar per window: every lane's steps in turn
                    emit(event='progress', window=wi + 1, windows=len(plan), step=li * b + a, steps=b * len(lanes))
                ctx = model.context(video, mt)
                known, pin = None, 0.0
                if indep and rerender.follow > 0 and carry:  # 1.2.9: continue the previous window
                    known = follow_latents(model, carry, start, new, li)
                    if known is not None:
                        pin = float(rerender.follow)
                        stats.setdefault('window_follow', []).append({'window': wi + 1, 'lane': li, 'latent_frames': int(known.shape[2]),
                                                                      'pixel_frames': 1 + 4 * (int(known.shape[2]) - 1), 'pin': pin})
                try:
                    z = (model.denoise(ctx, s, regions, progress=step, known=known, pin=pin) if known is not None
                         else model.denoise(ctx, s, regions, progress=step))
                except Stopped:
                    stats['cancelled'] = True
                    break
                decs[li] = model.decode_latents(z)[0].permute(1, 2, 3, 0).cpu().numpy()
                tw = _lap('model', tw)
                stats['windows_generated'] += 1
            if stats.get('cancelled'):
                break
            if indep and rerender.align and carry:           # 1.2.8: line the window up with the previous one
                for li in list(decs):
                    lcrop, lh, lw = lanes[li]['crop'], lanes[li]['h'], lanes[li]['w']
                    shared = [i for i in range(start, new) if i in carry and li in carry[i]]
                    if not shared:
                        continue
                    regions = [cv2.resize((masks[i][0] | masks[i][1])[lcrop].astype(np.float32), (lw, lh),
                                          interpolation=cv2.INTER_AREA) > 0 for i in shared]
                    warp, how = window_alignment([carry[i][li] for i in shared], [decs[li][i - start] for i in shared], regions)
                    if warp is not None:
                        decs[li] = align_frames(decs[li], warp)
                    stats.setdefault('window_align', []).append({'window': wi + 1, 'lane': li, **how})
            jobs = []                                        # this window's frames for the finish, in order
            for k, i in enumerate(idxs):
                if i < new and not (indep and i in carry):
                    continue
                dk = {li: dec[k] for li, dec in decs.items()}
                if indep:
                    if i in carry:                           # shared with the previous window: crossfade
                        t = np.float32((i - start + 1) / float(new - start + 1))
                        for li, c in carry.pop(i).items():
                            dk[li] = c if li not in dk else ((1.0 - t) * c + t * dk[li]).astype(np.float32)
                    if wi < len(plan) - 1 and i >= plan[wi + 1][0]:   # the next window shares it (full_last: from its start)
                        carry[i] = dk                        # the next window shares it: written then
                        continue
                for li, dki in dk.items():                   # what the next window reads: kept here, before the finish
                    lanes[li]['gen_work'][i] = dki
                jobs.append((i, dk, frs[i], codes.get(i), masks[i], rweights.get(i)))
            finisher.submit(jobs)
            for L in lanes:                                  # keep only what the next window reads
                for i in list(L['gen_work']):
                    if i < (plan[wi + 1][0] if wi < len(plan) - 1 else end - overlap):
                        del L['gen_work'][i]
            for i in list(masks):
                if i < start:
                    del masks[i]
                    rweights.pop(i, None)
        finisher.close()                             # every window's frames finished
        if pending is not None:                          # the last frame: nothing after it to spike against
            commit(pending, None)
    except BaseException:                            # noqa: BLE001 - the workers stopped, the error goes on
        finisher.close(swallow=True)
        writer.close(swallow=True)
        raise
    writer.close()                                   # every frame on disk before the report
    stats['seconds'] = round(time.time() - t0, 1)
    # 1.5 row 60: a fill stopped part-way says so and how far it got; the Review shows it (genfill_review.cpp)
    stats['frames_done'] = len(per_frame)
    stats['complete'] = not stats.get('cancelled') and len(per_frame) >= n_real
    stats['timing_seconds'] = {k: round(v, 1) for k, v in tm.items()}
    try:   # 1.5 Step 21: the model's parts, when RUDRA_GENFILL_PROFILE is set (rudra/genfill/model.py)
        from rudra.genfill import model as _gm
        if _gm._PROFILING:
            stats['model_parts_seconds'] = {k: round(v, 2) for k, v in _gm.PROFILE.items()}
    except Exception:  # noqa: BLE001
        pass
    stats['flagged_frames'] = sum(1 for f in per_frame if f['flagged'])
    stats['fallback_frames'] = sum(1 for f in per_frame if f['fell_back'])
    if settler is not None:
        stats['settle_alpha'] = settle_alpha
        stats['settled_pixels'] = settler.settled_pixels
    stats.update(flicker.report())
    stats.update(stripes.report())
    stats['region_fallback_frames'] = sum(1 for f in per_frame if f.get('regions_fell_back') and not f['fell_back'])
    stats.setdefault('fallback_regions', 0)
    stats['changed_pixels'] = sum(f['changed_pixels'] for f in per_frame)
    stats['changed_fraction'] = stats['changed_pixels'] / float(max(1, len(per_frame) * H * W))
    stats['generated_fraction'] = stats['generated_pixels'] / float(max(1, n_real * H * W))
    report = {'master': str(master), 'out': str(out), 'model': model.identity, 'settings': asdict(s), 'brightness': bid,
              'mask': asdict(ms), 'region': asdict(recon_region) if region_on else None, 'fallback': fallback, 'window': window, 'overlap': overlap, 'max_area': max_area,
              'view': getattr(view, 'identity', None), 'stats': stats, 'frames': per_frame,
              'review': {'folder': 'review', 'pictures': '<frame>.a.png master, .b.png fill, .mask.png rudra.generated',
                         'exposure_stops': -REVIEW_STOPS, 'temporal_flag_stops': TEMPORAL_FLAG},
              'contract': contract, 'rerender': asdict(rerender) if rerender is not None else None,
              'release_authorized': False}
    (out / 'genfill.json').write_text(json.dumps(report, indent=1, default=str))
    prov = (master if master.is_dir() else master.parent) / 'provenance.json'
    if prov.exists():
        (out / 'master_provenance.json').write_bytes(prov.read_bytes())
    return report


def checked_prompt_strength(v) -> float:
    """--prompt-strength / a request's prompt_strength: 0..2, finite."""
    x = float(v)
    if not (math.isfinite(x) and 0.0 <= x <= 2.0):
        raise ValueError(f'prompt_strength must be 0 to 2 (got {v})')
    return x


# 1.3.2 (26 Nov 2026): model.FillSettings.prompt_pass for what RUDRA runs. Measured on the gate shots
# (tmp/09V_test/v4_gates/run_prompt_check.py, 33 frames, 1.3.2's wording): 'single' against 'blend' moved the clipped
# areas by 0.006 stops on average (p95 0.026) on 09V and 0.003 (0.016) on 04, with the same gate results, in 20 to
# 26 % less time; a prompt at strength 1 now costs what no prompt costs. The library's own default stays 'blend'.
PROMPT_PASS = 'single'


def checked_prompt_pass(v) -> str:
    """--prompt-pass / a request's prompt_pass: 'blend' or 'single'."""
    x = str(v)
    if x not in ('blend', 'single'):
        raise ValueError(f'prompt_pass must be blend or single (got {v!r})')
    return x


def checked_shape_gain(v) -> float:
    """--shape-gain / a request's shape_gain: 0..2, finite (RUDRA 1.1 exposes it as Detail strength)."""
    x = float(v)
    if not (math.isfinite(x) and 0.0 <= x <= 2.0):
        raise ValueError(f'shape_gain must be 0 to 2 (got {v})')
    return x


def parse_region(text: str):
    """--region's JSON -> an enabled ReconstructionRegion, or None for ''."""
    from rudra.delivery.region import region_from_dict
    if not text or not text.strip():
        return None
    return region_from_dict(json.loads(text))


def request_region(r: dict, a):
    """A serve request's region: its own 'region' object (null = off) when it names one, else --region's."""
    from rudra.delivery.region import region_from_dict
    if 'region' in r:
        return region_from_dict(r['region']) if r['region'] else None
    return parse_region(a.region)


def pick_device(requested: str = 'auto'):
    """The device and the transformer's dtype (31 Oct 2026). CUDA in bfloat16 as before; on a Mac
    Apple's MPS in float32 (bfloat16 kernels are not complete there); else the CPU in float32.
    A device asked for that is not there falls back the same way."""
    import torch
    cuda = torch.cuda.is_available()
    mps = bool(getattr(torch.backends, 'mps', None)) and torch.backends.mps.is_available()
    if requested in ('auto', 'cuda') and cuda:
        return 'cuda', torch.bfloat16
    if requested in ('auto', 'cuda', 'mps') and mps:
        return 'mps', torch.float32
    return 'cpu', torch.float32


# 16 Nov 2026 (RUDRA 1.2.5): a GPU under 16 GB runs the fill in a lower-memory mode (model.WanFill
# set_memory_mode). A 16 GB or larger card runs the fill exactly as it was gated ('off'); a smaller one
# gets 'on'. Which card sizes AI fill is offered on (setup.py MIN_MEMORY_GB, the app's Check this
# computer) is decided from tools/bench_genfill_memory.py's measurements, not guessed: still 16 GB.
LOW_MEMORY_BELOW_GB = 15.5
# 1.5 row 57 (8 Dec 2026, reports/row57/vae_bench.md): on the 16 GB RTX 4080 SUPER, 'off' reserved 16.19 GB and the VAE
# decode crawled for want of memory (87 s a 33-frame window); 'swap' gave the same picture bit for bit, 12.69 GB, the
# decode in 5.4 s and the window in 131 s against 488 s. So a card under SWAP_BELOW_GB (the 16 GB ones) swaps; a
# 24 GB card has the room and runs as gated ('off').
SWAP_BELOW_GB = 20.0


def gpu_memory_gb(device: str) -> float | None:
    """The memory the fill may use on this GPU: the card's, or the test cap (RUDRA_GENFILL_MEMORY_CAP_GB)."""
    if device != 'cuda':
        return None
    import torch
    total = torch.cuda.get_device_properties(0).total_memory / 2**30
    cap = os.environ.get('RUDRA_GENFILL_MEMORY_CAP_GB', '').strip()
    return min(total, float(cap)) if cap else total


def apply_memory_cap(device: str) -> float | None:
    """RUDRA_GENFILL_MEMORY_CAP_GB=10 makes PyTorch on a bigger card stop at 10 GB, as a 10 GB card would
    (the benchmark's way to try a card size it does not have). Unset: nothing changes."""
    cap = os.environ.get('RUDRA_GENFILL_MEMORY_CAP_GB', '').strip()
    if device != 'cuda' or not cap:
        return None
    import torch
    total = torch.cuda.get_device_properties(0).total_memory / 2**30
    torch.cuda.set_per_process_memory_fraction(min(1.0, float(cap) / total))
    return float(cap)


def memory_mode(requested: str, memory_gb: float | None) -> str:
    """--low-memory: 'auto' is 'on' under LOW_MEMORY_BELOW_GB of GPU memory, 'swap' under SWAP_BELOW_GB (row 57: the
    same picture, faster on a 16 GB card), else 'off' (as gated)."""
    if requested != 'auto':
        return requested
    if memory_gb is None:
        return 'off'
    if memory_gb < LOW_MEMORY_BELOW_GB:
        return 'on'
    return 'swap' if memory_gb < SWAP_BELOW_GB else 'off'


def memory_report(device: str) -> dict:
    """The GPU memory the run used at its peak (torch's own counters), for the log and the benchmark."""
    if device != 'cuda':
        return {}
    import torch
    return {'peak_allocated_gb': round(torch.cuda.max_memory_allocated() / 2**30, 2),
            'peak_reserved_gb': round(torch.cuda.max_memory_reserved() / 2**30, 2)}


def brightness_settings(a, offset: float, shape_gain: float | None = None):
    """The v3 brightness split (brightness.json beside the LoRA, or --brightness-model), or None."""
    bm = a.brightness_model
    if bm == 'auto':
        cand = Path(a.lora).parent / 'brightness.json'
        bm = str(cand) if cand.exists() else 'none'
    if bm == 'none':
        return None
    from .brightness import BrightnessEstimator, BrightnessSettings
    from .model import sha256_file
    return BrightnessSettings(BrightnessEstimator.load(bm), offset, a.shape_gain if shape_gain is None else shape_gain,
                              identity={'estimator': bm, 'estimator_sha256': sha256_file(bm)})


def prepare_prompts(bank, texts, emit) -> None:
    """The prompts' embeddings, before the fill (6 Nov 2026). A prompt not in the cache loads umT5
    (about 11 GB, on the CPU) once to embed it: a minute or more with nothing on screen, so the app
    is told first ({"event": "embedding", "prompts": [...]}) and can say why it waits."""
    texts = [t for t in dict.fromkeys(texts) if t]
    new = [t for t in texts if not bank.has(t)]
    if new:
        emit(event='embedding', prompts=new, text=f'embedding {len(new)} new prompt(s): once, a minute or more')
    t0 = time.time()
    for t in texts:
        bank.get(t)
    bank.release()
    if new:   # the log only (stderr): how long a new prompt took, and where (1.3.2)
        where = getattr(bank, 'encoder_device', None) or '?'
        print(f'prompts: {len(new)} new embedded in {time.time() - t0:.1f} s on the {where}', file=sys.stderr, flush=True)


def serve(model, view, a, emit, FillSettings) -> int:
    """The app's AI fill preview (4 Nov 2026): the model stays loaded, so a setting changed and
    previewed again costs the fill, not the 1-2 minutes of loading. One JSON object per stdin line:
        {"id": 3, "master": <EXR folder>, "out": <new folder>, "glob": "*.exr",
         "tau_high": 250, "tau_low": -1, "seed": 0, "steps": 30, "brightness_offset": 0.0,
         "prompt_highlight": "", "prompt_shadow": "", "window": 33, "overlap": 8,
         "prompt_strength": 1.0, "shape_gain": 1.0, "region": {...} or null, "fallback": "none", "settle_alpha": 0.0,
         "focus": "frame" | "region" | "areas"}
    (any field left out takes the command line's value). Every event of a request carries its
    id; it ends with {"event": "done", "ok": true, "id": ..., ...} or an "error". 'cancel'
    stops the request running at its next step; 'quit' or the end of stdin ends the server."""
    import queue
    requests: queue.Queue = queue.Queue()
    stop = threading.Event()

    def reader():
        for line in sys.stdin:
            line = line.strip()
            if not line:
                continue
            if line == 'cancel':
                stop.set()
                continue
            if line == 'quit':
                break
            try:
                requests.put(json.loads(line))
            except ValueError as e:
                emit(event='error', ok=False, error='ValueError', detail=f'not a JSON request: {e}')
        requests.put(None)
    threading.Thread(target=reader, daemon=True).start()
    emit(event='serving')
    while True:
        r = requests.get()
        if r is None:
            return 0
        stop.clear()
        rid = r.get('id')
        tagged = lambda **o: emit(id=rid, **o)   # noqa: E731
        try:
            s = FillSettings(steps=int(r.get('steps', a.steps)), seed=int(r.get('seed', a.seed)),
                             guidance=float(r.get('guidance', a.guidance)),
                             negative=str(r.get('negative', a.negative)),
                             prompt_highlight=str(r.get('prompt_highlight', a.prompt_highlight)),
                             prompt_shadow=str(r.get('prompt_shadow', a.prompt_shadow)),
                             prompt_strength=checked_prompt_strength(r.get('prompt_strength', a.prompt_strength)),
                             prompt_pass=checked_prompt_pass(r.get('prompt_pass', a.prompt_pass)),
                             solver=str(r.get('solver', a.solver)))
            prepare_prompts(model.prompts, [s.prompt, s.prompt_highlight, s.prompt_shadow, s.negative], tagged)
            ms = MaskSettings(tau_high=int(r.get('tau_high', a.tau_high)), tau_low=int(r.get('tau_low', a.tau_low)),
                              blend_high=a.blend_high, blend_low=a.blend_low, feather=a.feather,
                              max_gain_stops=a.max_gain_stops,
                              first_frame=bool(r.get('mask_first_frame', a.mask_first_frame))).check()
            out = Path(r['out'])
            if out.exists():
                raise FileExistsError(f'{out} exists: the fill writes a new folder')
            rep = fill_master(Path(r['master']), out, model, view, s, ms, int(r.get('window', a.window)),
                              int(r.get('overlap', a.overlap)), a.max_area, tagged, cancel=stop.is_set,
                              pattern=str(r.get('glob', '*.exr')),
                              brightness=brightness_settings(a, float(r.get('brightness_offset', a.brightness_offset)),
                                                             checked_shape_gain(r.get('shape_gain', a.shape_gain))),
                              region=request_region(r, a), fallback=str(r.get('fallback', a.fallback)),
                              settle_alpha=float(r.get('settle_alpha', a.settle_alpha)),
                              keep_master_layer=bool(r.get('keep_master_layer', a.keep_master_layer)),
                              preroll=int(r.get('preroll', a.preroll)), pipeline=not bool(r.get('serial', a.serial)),
                              focus=str(r.get('focus', a.focus)),
                              rerender=Rerender(str(r.get('source', a.source)), str(r.get('condition', a.condition)),
                                                str(r.get('rerender_hue', a.rerender_hue)), float(r.get('rerender_colour', a.rerender_colour)),
                                                float(r.get('rerender_level', a.rerender_level)),
                                                float(r.get('rerender_smooth', a.rerender_smooth)),
                                                int(r.get('source_start', a.source_start)),
                                                float(r.get('rerender_dip', a.rerender_dip)),
                                                float(r.get('rerender_still', a.rerender_still)),
                                                bool(r.get('rerender_independent', a.rerender_independent)),
                                                float(r.get('rerender_rise', a.rerender_rise)),
                                                float(r.get('rerender_calm', a.rerender_calm)),
                                                bool(r.get('rerender_keep_detail', a.rerender_keep_detail)),
                                                bool(r.get('rerender_align', a.rerender_align)),
                                                float(r.get('rerender_follow', a.rerender_follow)),
                                                bool(r.get('rerender_full_last', a.rerender_full_last)),
                                                hold_mode(r.get('rerender_hold_clipped', a.rerender_hold_clipped)),
                                                int(r.get('rerender_steady', a.rerender_steady)),
                                                bool(r.get('rerender_cap_master', a.rerender_cap_master)),
                                                float(r.get('rerender_blend_still', a.rerender_blend_still)),
                                                float(r.get('rerender_hold_calm', a.rerender_hold_calm)),
                                                bool(r.get('rerender_fast_low', a.rerender_fast_low)),
                                                bool(r.get('rerender_level_master', a.rerender_level_master)),
                                                int(r.get('rerender_from_code', a.rerender_from_code)),
                                                int(r.get('rerender_full_code', a.rerender_full_code)), a.isolated_lights)
                              if r.get('region_rerender', a.region_rerender) and r.get('source', a.source) else None)
            tagged(event='done', ok=True, out=str(out), **rep['stats'])
        except Exception as e:  # noqa: BLE001 - one failed request does not end the server
            tagged(event='error', ok=False, error=type(e).__name__, detail=str(e))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--master', default='', help='required unless --serve')
    ap.add_argument('--out', default='', help='required unless --serve')
    ap.add_argument('--serve', action='store_true',
                    help='load the model once, then fill one JSON request per stdin line (the app\'s preview); '
                         "'cancel' stops the request running, 'quit' or end of input ends")
    ap.add_argument('--base', required=True, help='Wan2.1-VACE-1.3B-diffusers folder')
    ap.add_argument('--lora', required=True, help='RUDRA genfill LoRA (.safetensors)')
    ap.add_argument('--prompt-cache', default='', help='prompt embeddings folder (default: beside the LoRA)')
    ap.add_argument('--tau-high', type=int, default=MaskSettings.tau_high)
    ap.add_argument('--tau-low', type=int, default=MaskSettings.tau_low)
    ap.add_argument('--prompt-highlight', default='')
    ap.add_argument('--prompt-shadow', default='')
    ap.add_argument('--seed', type=int, default=0)
    ap.add_argument('--steps', type=int, default=30)
    ap.add_argument('--solver', choices=('unipc', 'euler'), default='unipc',
                    help="1.5: 'euler' for a distilled LoRA (v6); 'unipc' for every LoRA before it")
    ap.add_argument('--guidance', type=float, default=1.0)
    ap.add_argument('--negative', default='', help='with --guidance above 1: the prompt guided away from ("" the empty prompt)')
    ap.add_argument('--prompt-pass', default=PROMPT_PASS, choices=('blend', 'single'),
                    help="1.3.2: one region prompt at strength 1: 'blend' (two passes a step, as gated) or 'single' (one)")
    ap.add_argument('--window', type=int, default=33)
    ap.add_argument('--overlap', type=int, default=8)
    ap.add_argument('--max-area', type=int, default=832 * 480)
    ap.add_argument('--device', default='auto', help='auto (CUDA, else Apple MPS, else CPU), cuda, mps or cpu')
    ap.add_argument('--low-memory', default='auto', choices=('auto', 'off', 'swap', 'tile', 'on'),
                    help="GPU memory mode (model.py): 'swap' moves the transformer off the GPU while the VAE runs "
                         "(same result), 'tile' tiles the VAE, 'on' both; 'auto' is 'on' under 15.5 GB, 'swap' under 20 GB (a 16 GB card), else 'off'")
    ap.add_argument('--ocio-threads', type=int, default=8)
    ap.add_argument('--json', action='store_true')
    ap.add_argument('--blend-high', type=int, default=MaskSettings.blend_high,
                    help='blend the fill only at max code >= this (v1.1: 255; v1 blended the whole region)')
    ap.add_argument('--blend-low', type=int, default=MaskSettings.blend_low, help='with shadows on: only at max code <= this')
    ap.add_argument('--feather', type=int, default=MaskSettings.feather, help='soft edge in pixels (v1: 6)')
    ap.add_argument('--max-gain-stops', type=float, default=MaskSettings.max_gain_stops,
                    help='v2: the fill at most this many stops brighter than the master (0 = no cap; v1/v1.1 had none)')
    ap.add_argument('--brightness-model', default='auto',
                    help="v3 brightness estimator (.json): 'auto' = brightness.json beside the LoRA if there, 'none' = the model's own brightness (v1-v2)")
    ap.add_argument('--brightness-offset', type=float, default=0.0, help="the artist's offset, stops, added to every clipped area's estimate")
    ap.add_argument('--shape-gain', type=float, default=1.0, help='how strongly the generated shape varies the brightness inside a clipped area')
    ap.add_argument('--prompt-strength', type=float, default=1.0,
                    help='RUDRA 1.1: how strongly a region prompt steers its region (0..2; 1 = as v3 was gated)')
    ap.add_argument('--fallback', default='none', choices=FALLBACKS,
                    help="RUDRA 1.1: 'spikes' writes the master's own frame where the fill flickers for one frame; "
                         "1.3.1 'regions' does it one fill region at a time")
    ap.add_argument('--settle-alpha', type=float, default=0.25,
                    help="1.5: where the source holds still, the fill's blend weight is averaged over frames (this frame's "
                         "share, 0..1; 0 = off). On by default (29 Nov 2026): 0.25 took 04's fill flicker from 0.226 to 0.098 "
                         "stop p95 with L, S, O and the other fills unchanged (tmp/CHECK_SETTLE_1_5.ps1; rudra/genfill/settle.py)")
    ap.add_argument('--focus', default='frame', choices=FOCUS,
                    help="'region': the model draws only the box around what the shot fills, at the working size (more detail); "
                         "'areas': one box per group of areas, each at up to the working size (far-apart highlights in 4K)")
    ap.add_argument('--region', default='',
                    help='RUDRA 1.1: the reconstruction region as JSON (native reconstruction_region_json); '
                         'the fill acts only inside it')
    ap.add_argument('--serial', action='store_true',
                    help='1.5: finish and write each frame on the main thread, not while the GPU draws the next window '
                         '(the same output; slower)')
    ap.add_argument('--rerender-fast-low', action='store_true',
                    help="1.5 (v6): finish_rerender's 64-px blur at a quarter of the size (at most 0.007 stop; off for v5)")
    ap.add_argument('--preroll', type=int, default=0,
                    help='1.5 (v6): fill a mirrored pre-roll of this many frames first (never written), so frame 1 is not a window start')
    ap.add_argument('--keep-master-layer', action='store_true',
                    help='1.5: keep the picture before the fill as master.R/G/B in each filled ACEScg frame')
    ap.add_argument('--glob', default='*.exr', help="the master folder's frames to fill (fnmatch, e.g. 'SH010.*.exr')")
    ap.add_argument('--region-rerender', action='store_true',
                    help='v4: re-render the whole mask from the source\'s codes; the SDR codes inside it are NOT kept (needs --source)')
    ap.add_argument('--source', default='', help='with --region-rerender: the movie or folder of stills the master was made from')
    ap.add_argument('--source-start', type=int, default=0,
                    help='with --region-rerender: the source frame the first master frame was made from (default 0: the whole shot)')
    ap.add_argument('--condition', default='bt1886', choices=Rerender.CONDITIONS,
                    help="with --region-rerender: what the model is conditioned on, the route's inverse (bt1886: code ^ 2.4; aces)")
    ap.add_argument('--rerender-hue', default='model', choices=RERENDER_HUES,
                    help="with --region-rerender: 'source' keeps the fill's luminance and takes the source's colour")
    ap.add_argument('--rerender-colour', type=float, default=0.0,
                    help="with --rerender-hue source: the share of the model's own colour kept, 0..1 (e.g. 0.3)")
    ap.add_argument('--rerender-level', type=float, default=0.0,
                    help="with --region-rerender: the level where the source is clipped, in SDR whites (e.g. 3): the model's "
                         "detail on it, crossfaded into the master by the source's code; 0 keeps the model's own level")
    ap.add_argument('--rerender-smooth', type=float, default=0.0,
                    help="with --region-rerender: how much of the previous frame's fill luminance is kept, 0..1 (e.g. 0.8); 0 is off")
    ap.add_argument('--rerender-dip', type=float, default=0.0,
                    help="with --rerender-level: the fill's fine detail at most this many stops under its surroundings "
                         "(e.g. 0.3: no dark smudges beside a silhouette); 0 is off, the fill as gated")
    ap.add_argument('--rerender-still', type=float, default=0.0,
                    help="with --region-rerender: the share of the previous frame's fill kept where the source holds still "
                         "(within 2 codes), in place of --rerender-smooth there (e.g. 0.9); 0 is off")
    ap.add_argument('--rerender-calm', type=float, default=0.0,
                    help="with --region-rerender: the share of the previous frame's fill kept where the source holds still "
                         "and the fill would jump by more than 0.1 stops (fully from 0.3), e.g. 0.9; 0 is off")
    ap.add_argument('--rerender-rise', type=float, default=0.0,
                    help="with --rerender-level: where the source sits at full code the level keeps climbing with the depth "
                         "into that core, up to this many stops over the level (e.g. 1: no flat plate in sky glare); 0 is off")
    ap.add_argument('--rerender-independent', action='store_true',
                    help="with --region-rerender: every window from the source alone, the overlaps crossfaded, not chained "
                         "(the model's detail stays the same along the shot)")
    ap.add_argument('--rerender-keep-detail', action='store_true',
                    help="with --region-rerender (1.2.7): thin or broken-up parts of the region (a grating, a railing) and "
                         "areas under 0.05 %% of the frame (a lamp) keep the master instead of being redrawn")
    ap.add_argument('--rerender-align', action='store_true',
                    help="with --rerender-independent (1.2.8): line each window up with the previous one (a shift measured "
                         "on the frames they share) before the crossfade, so a horizon does not slide")
    ap.add_argument('--rerender-follow', type=float, default=0.0,
                    help="with --rerender-independent (1.2.9): each window continues the previous one over the frames "
                         "they share, held for this share of the steps (0..1; 0 off). Try 0.5-0.7")
    ap.add_argument('--rerender-steady', type=int, default=0,
                    help="with --region-rerender (1.3, AI fill v5): where the source clips and holds still, the fill's "
                         "luminance is the median of its last N frames (no shimmer on a still lamp, nothing held of its "
                         "own); 0 is off, the app uses 7")
    ap.add_argument('--save-raw', default='',
                    help="with --region-rerender: also write each frame's fill before the finish and its weight "
                         "(<frame>.fill.npy, .weight.npy, float16) into this folder, to try finishes offline")
    ap.add_argument('--rerender-hold-clipped', nargs='?', const='all', default='', type=hold_mode,
                    help="with --rerender-calm: a pixel the source clips and holds still has its jump held whatever its "
                         "trust. 'thin' (the app's with AI fill v5): only inside a thin clipped shape (a strip light, a "
                         "tube, a small lamp); alone or 'all' (v5b research): everywhere, which also held a drifting "
                         "antenna's ghosts in a wide clipped sky; 'dips', 'release': tried, weaker")
    ap.add_argument('--rerender-cap-master', action='store_true',
                    help="with --region-rerender and a level (1.3, the app's on the learned route with AI fill v5): the "
                         "master's share of a region pixel is never brighter than the fill there. The learned master "
                         "rebuilds a clipped area brighter than the fill and unsteady near the clip; the analytic one "
                         "sits under the fill's level, where this changes nothing")
    ap.add_argument('--rerender-blend-still', type=float, default=0.0,
                    help="with --region-rerender and a level (1.3): where the code the crossfade follows holds still "
                         "(2 codes), its mix keeps this share of the previous frame's. The codec's noise near the clip "
                         "moved the mix and so the pixel (01V: up to 0.2 stops); 0 is off")
    ap.add_argument('--rerender-hold-calm', type=float, default=0.0,
                    help="with --rerender-hold-clipped (1.3): the share a held pixel keeps for a jump, instead of "
                         "--rerender-calm (v5 redraws the inside of a thin clipped shape a little differently every "
                         "frame); 0 uses --rerender-calm")
    ap.add_argument('--mask-first-frame', action='store_true',
                    help="1.3 (the app's on the learned route with AI fill v5): a newly clipped pixel joins the mask at "
                         "its first clipped frame, not its second (the mask's EMA still decides when it leaves)")
    ap.add_argument('--rerender-full-last', action='store_true',
                    help="with --region-rerender (1.2.9): the last window is a whole window started earlier, sharing more "
                         "frames with the one before, not a short window padded with copies of the last frame")
    ap.add_argument('--rerender-level-master', action='store_true',
                    help="with --rerender-level (1.5 Step 17): the model's detail on the master's own level, not on "
                         "level x white: the fill adds detail, not brightness")
    ap.add_argument('--rerender-from-code', type=int, default=0,
                    help="with --rerender-level (1.5 Step 17): the crossfade into the master starts at this code (0: tau-high)")
    ap.add_argument('--isolated-lights', action='store_true', default=os.getenv('RUDRA_ISOLATED_LIGHTS') == '1',
                    help='Experimental v5 isolation of narrow lights and translated highlight levels')
    ap.add_argument('--rerender-full-code', type=int, default=0,
                    help="with --rerender-level (1.5 Step 17): ... and is the whole fill from this code (0: 253)")
    a = ap.parse_args(argv)
    if not a.serve and (not a.master or not a.out):
        ap.error('--master and --out are required (or --serve)')
    if a.region_rerender and not a.source and not a.serve:
        ap.error('--region-rerender needs --source')
    emit = Emitter(a.json or a.serve)
    try:
        import torch
        from rudra.aces_view import ACES2View
        from .model import FillSettings, WanFill
        out = Path(a.out) if a.out else None
        if out is not None and not a.serve and out.exists():
            raise FileExistsError(f'{out} exists: the fill writes a new folder')
        device, dtype = pick_device(a.device)
        apply_memory_cap(device)                         # the benchmark's stand-in for a smaller card
        t0 = time.time()
        cache = Path(a.prompt_cache) if a.prompt_cache else Path(a.lora).with_suffix('').parent / 'prompt_cache'
        checked_shape_gain(a.shape_gain)
        region = parse_region(a.region)                  # refused before the model loads
        s = FillSettings(steps=a.steps, seed=a.seed, guidance=a.guidance, negative=a.negative,
                         prompt_highlight=a.prompt_highlight, prompt_shadow=a.prompt_shadow,
                         prompt_strength=checked_prompt_strength(a.prompt_strength),
                         prompt_pass=checked_prompt_pass(a.prompt_pass), solver=a.solver)
        # The prompts before the model (1.3.2), on the CPU. Reading only the prompt's own tokens took a new prompt
        # from 516.6 s to 1.2 s on the CPU (the same embedding, cosine 1.0); on the GPU it took longer (8 s in a
        # fill, most of it moving the 11 GB encoder there), so the GPU (PromptBank 'auto') is not used.
        from .model import PromptBank
        bank = PromptBank(a.base, cache, device='cpu', dtype=dtype)
        prepare_prompts(bank, [s.prompt, s.prompt_highlight, s.prompt_shadow, s.negative], emit)
        if device == 'cuda':
            torch.cuda.reset_peak_memory_stats()        # the fill's own peak in memory_report, not the text encoder's
        model = WanFill.load(a.base, a.lora, device=device, dtype=dtype, prompt_cache=cache, prompts=bank)
        model.set_memory_mode(memory_mode(a.low_memory, gpu_memory_gb(device)))
        view = ACES2View(threads=max(1, min(16, a.ocio_threads)))
        emit(event='ready', device=device, load_seconds=round(time.time() - t0, 1), model=model.identity)
        if a.serve:
            return serve(model, view, a, emit, FillSettings)
        ms = MaskSettings(tau_high=a.tau_high, tau_low=a.tau_low, blend_high=a.blend_high,
                          blend_low=a.blend_low, feather=a.feather,
                          max_gain_stops=a.max_gain_stops, first_frame=a.mask_first_frame).check()
        stop = threading.Event()
        if a.json:
            watch_stdin(stop)
        brightness = brightness_settings(a, a.brightness_offset)
        def run_fill():
            return fill_master(Path(a.master), out, model, view, s, ms, a.window, a.overlap, a.max_area, emit,
                          cancel=stop.is_set, pattern=a.glob, brightness=brightness, region=region,
                          fallback=a.fallback, focus=a.focus, settle_alpha=a.settle_alpha,
                          keep_master_layer=a.keep_master_layer, preroll=a.preroll, pipeline=not a.serial,
                          rerender=Rerender(a.source, a.condition, a.rerender_hue, a.rerender_colour, a.rerender_level, a.rerender_smooth,
                                            a.source_start, a.rerender_dip, a.rerender_still, a.rerender_independent,
                                            a.rerender_rise, a.rerender_calm, a.rerender_keep_detail, a.rerender_align,
                                            a.rerender_follow, a.rerender_full_last, hold_mode(a.rerender_hold_clipped), a.rerender_steady,
                                            a.rerender_cap_master, a.rerender_blend_still, a.rerender_hold_calm,
                                            a.rerender_fast_low, a.rerender_level_master, a.rerender_from_code,
                                            a.rerender_full_code, a.isolated_lights)
                          if a.region_rerender else None, save_raw=Path(a.save_raw) if a.save_raw else None)
        try:
            rep = run_fill()
        except torch.cuda.OutOfMemoryError:
            # 1.5 row 57: out of GPU memory (another program took some since the start): once more in low-memory mode
            # ('on': swap and the VAE in tiles), as the OFX plug-in's job does. The frames are written again.
            if model.memory_mode == 'on' or stop.is_set():
                raise
            emit(event='note', text='Not enough GPU memory, so the fill is drawn again in low-memory mode '
                                    '(the same frames, a little slower).')
            torch.cuda.empty_cache()
            model.set_memory_mode('on')
            rep = run_fill()
        emit(event='done', ok=True, out=str(out), memory=memory_report(device) | {'mode': model.memory_mode},
             **rep['stats'])
        return 0
    except Exception as e:  # noqa: BLE001 - every failure goes to the app as one line
        emit(event='error', ok=False, error=type(e).__name__, detail=str(e))
        if not a.json:
            raise
        return 2


if __name__ == '__main__':
    from ._pillow_guard import block_imagemath

    block_imagemath()
    sys.exit(main())
