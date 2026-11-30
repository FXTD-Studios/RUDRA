"""1.5 Step 8: the SDR paths a training pair is rendered through (render family "mix:v2").

mix:v1 (sdr_render.py) draws one of six stand-in curves. Real SDR was made
through a handful of real paths, and v2 draws from those, each checked against
a frame the real tool rendered (pipeline/check_sdr_paths.py) before it may be
drawn:

  aces1     ACES 1.3 SDR Video, through OpenColorIO's built-in studio config
  aces2     ACES 2.x SDR 100 nits (Rec.709), likewise                (OCIO >= 2.4)
  bt2390    a PQ master tone mapped to 100 nits by the ITU-R BT.2390 EETF
            (from a 1000 or 4000-nit master): how an HDR-first show's SDR is often made
  hable / agx / reinhard / clip / camera_log
            mix:v1's curves (Hable kept by name: the game / CG look)
  lut:<id>  a camera vendor's look LUT, applied the vendor's way: scene linear
            to the camera's gamut and log, then the .cube. ARRI K1S1 (LogC3 /
            LogC4), RED IPP2 (Log3G10 / REDWideGamutRGB), Sony s709 (S-Log3 /
            S-Gamut3.Cine). The LUT files are the vendors' (configs/sdr_luts.json
            says where they are and under which terms); none ship with RUDRA.
  resolve   DaVinci Resolve's DRT: no public formula, so only from frames
            Resolve rendered. Listed, never drawn, until such a set exists.

Each path can take a random grade (lift / gamma / gain per channel, contrast,
saturation) in display light, then the display encoding (BT.1886, or sRGB for
the CG curves), 8 bits, and the damage stage (pipeline/damage.py: resize,
sharpen, JPEG / H.264 / HEVC 4:2:0 at a bitrate). Exposure is drawn within
+/- 2 EV. Everything drawn goes into the recipe, which rides on the pair.

Scene linear in, diffuse white 1.0 (18 % grey 0.18, 203 nits), Rec.709 or
Rec.2020 primaries (``primaries``). numpy + OpenCV; OCIO and ffmpeg optional.
"""
from __future__ import annotations

import json
from functools import lru_cache
from pathlib import Path

import numpy as np

from pipeline import damage as damage_mod
from pipeline import sdr_render

RENDER_VERSION = "mix:v2"
EV_JITTER = 2.0
DIFFUSE_WHITE_NITS = 203.0

# ---------------------------------------------------------------- primaries (RGB -> XYZ, D65)
_TO_XYZ = {
    "rec709": np.array([[0.4123908, 0.3575843, 0.1804808],
                        [0.2126390, 0.7151687, 0.0721923],
                        [0.0193308, 0.1191948, 0.9505322]]),
    "rec2020": np.array([[0.6369580, 0.1446169, 0.1688810],
                         [0.2627002, 0.6779981, 0.0593017],
                         [0.0000000, 0.0280727, 1.0609851]]),
    "p3d65": np.array([[0.4865709, 0.2656677, 0.1982173],
                       [0.2289746, 0.6917385, 0.0792869],
                       [0.0000000, 0.0451134, 1.0439444]]),
    "awg3": np.array([[0.638008, 0.214704, 0.097744],
                      [0.291954, 0.823841, -0.115795],
                      [0.002798, -0.067034, 1.153294]]),
    "awg4": np.array([[0.704858320407232, 0.129760295170463, 0.115837311473976],
                      [0.254524176404027, 0.781477732712002, -0.036001909116029],
                      [0.0, 0.0, 1.089057750759878]]),
    "rwg": np.array([[0.735275, 0.068609, 0.146571],
                     [0.286694, 0.842979, -0.129673],
                     [-0.079681, -0.347343, 1.516082]]),
    "sgamut3cine": np.array([[0.5990839208, 0.2489255161, 0.1024464902],
                             [0.2150758201, 0.8850685017, -0.1001443219],
                             [-0.0320658495, -0.0276583907, 1.1487819910]]),
}


def rgb_to_rgb(src: str, dst: str) -> np.ndarray:
    return (np.linalg.inv(_TO_XYZ[dst]) @ _TO_XYZ[src]).astype(np.float32)


def _mat(img: np.ndarray, m: np.ndarray) -> np.ndarray:
    return np.einsum("...c,dc->...d", img.astype(np.float32), m).astype(np.float32)


# ---------------------------------------------------------------- camera log encodings (scene linear -> code 0..1)
def logc3(x: np.ndarray) -> np.ndarray:          # ARRI LogC3, EI 800
    cut, a, b, c, d, e, f = 0.010591, 5.555556, 0.052272, 0.247190, 0.385537, 5.367655, 0.092809
    x = np.asarray(x, np.float64)
    return np.where(x > cut, c * np.log10(np.maximum(a * x + b, 1e-12)) + d, e * x + f).astype(np.float32)


def logc4(x: np.ndarray) -> np.ndarray:          # ARRI LogC4
    a = (2.0 ** 18 - 16.0) / 117.45
    b = (1023.0 - 95.0) / 1023.0
    c = 95.0 / 1023.0
    s = (7.0 * np.log(2.0) * 2.0 ** (7.0 - 14.0 * c / b)) / (a * b)
    t = (2.0 ** (14.0 * (-c / b) + 6.0) - 64.0) / a
    x = np.asarray(x, np.float64)
    return np.where(x >= t, (np.log2(np.maximum(a * x + 64.0, 1e-12)) - 6.0) / 14.0 * b + c,
                    (x - t) / s).astype(np.float32)


def log3g10(x: np.ndarray) -> np.ndarray:        # RED Log3G10 (v3)
    a, b, c, g = 0.224282, 155.975327, 0.01, 15.1927
    x = np.asarray(x, np.float64) + c
    return np.where(x < 0.0, x * g, a * np.log10(np.maximum(x * b + 1.0, 1e-12))).astype(np.float32)


def slog3(x: np.ndarray) -> np.ndarray:          # Sony S-Log3
    x = np.asarray(x, np.float64)
    return np.where(x >= 0.01125,
                    (420.0 + np.log10(np.maximum((x + 0.01) / 0.19, 1e-12)) * 261.5) / 1023.0,
                    (x * (171.2102946929 - 95.0) / 0.01125 + 95.0) / 1023.0).astype(np.float32)


LOG_ENCODINGS = {"logc3": logc3, "logc4": logc4, "log3g10": log3g10, "slog3": slog3}


# ---------------------------------------------------------------- .cube LUTs
class CubeLut:
    """A 3D .cube LUT (Resolve / Adobe layout: red fastest), applied by trilinear interpolation."""

    def __init__(self, table: np.ndarray, lo: np.ndarray, hi: np.ndarray, title: str = ""):
        self.table, self.lo, self.hi, self.title = table.astype(np.float32), lo.astype(np.float32), hi.astype(np.float32), title
        self.size = table.shape[0]

    @staticmethod
    def read(path: str | Path) -> "CubeLut":
        size, lo, hi, title, rows = 0, np.zeros(3), np.ones(3), "", []
        for raw in Path(path).read_text(encoding="utf-8", errors="replace").splitlines():
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            key = line.split()[0].upper()
            if key == "TITLE":
                title = line[5:].strip().strip('"')
            elif key == "LUT_3D_SIZE":
                size = int(line.split()[1])
            elif key == "LUT_1D_SIZE":
                raise ValueError(f"{path}: a 1D LUT, not a 3D look")
            elif key == "DOMAIN_MIN":
                lo = np.array([float(v) for v in line.split()[1:4]])
            elif key == "DOMAIN_MAX":
                hi = np.array([float(v) for v in line.split()[1:4]])
            elif key[0].isdigit() or key[0] in "-.":
                rows.append([float(v) for v in line.split()[:3]])
        if size < 2 or len(rows) != size ** 3:
            raise ValueError(f"{path}: LUT_3D_SIZE {size} with {len(rows)} entries")
        # red fastest: index = r + g*N + b*N*N  ->  table[b, g, r]
        table = np.asarray(rows, np.float32).reshape(size, size, size, 3)
        return CubeLut(table, lo, hi, title)

    def apply(self, rgb: np.ndarray) -> np.ndarray:
        n = self.size
        x = (np.asarray(rgb, np.float32) - self.lo) / (self.hi - self.lo)
        x = np.clip(x, 0.0, 1.0) * (n - 1)
        i0 = np.minimum(np.floor(x).astype(np.int32), n - 2)
        f = x - i0
        r0, g0, b0 = i0[..., 0], i0[..., 1], i0[..., 2]
        fr, fg, fb = f[..., 0:1], f[..., 1:2], f[..., 2:3]
        t = self.table
        c000, c100 = t[b0, g0, r0], t[b0, g0, r0 + 1]
        c010, c110 = t[b0, g0 + 1, r0], t[b0, g0 + 1, r0 + 1]
        c001, c101 = t[b0 + 1, g0, r0], t[b0 + 1, g0, r0 + 1]
        c011, c111 = t[b0 + 1, g0 + 1, r0], t[b0 + 1, g0 + 1, r0 + 1]
        c00 = c000 + (c100 - c000) * fr
        c10 = c010 + (c110 - c010) * fr
        c01 = c001 + (c101 - c001) * fr
        c11 = c011 + (c111 - c011) * fr
        c0 = c00 + (c10 - c00) * fg
        c1 = c01 + (c11 - c01) * fg
        return (c0 + (c1 - c0) * fb).astype(np.float32)


DEFAULT_LUT_CONFIG = Path(__file__).resolve().parents[1] / "configs" / "sdr_luts.json"


def load_lut_config(path: str | Path | None = None) -> dict:
    """{id: {file, encoding, gamut, output, licence, ...}} for the entries whose file is there."""
    p = Path(path) if path else DEFAULT_LUT_CONFIG
    if not p.is_file():
        return {}
    cfg = json.loads(p.read_text(encoding="utf-8")).get("luts", {})
    return {k: v for k, v in cfg.items() if Path(v.get("file", "")).is_file()}


@lru_cache(maxsize=16)
def _lut(file: str) -> CubeLut:
    return CubeLut.read(file)


# ---------------------------------------------------------------- BT.2390 EETF
_M1, _M2, _C1, _C2, _C3 = 2610 / 16384, 2523 / 4096 * 128, 3424 / 4096, 2413 / 4096 * 32, 2392 / 4096 * 32


def pq_encode(nits: np.ndarray) -> np.ndarray:
    y = np.clip(np.asarray(nits, np.float64) / 10000.0, 0.0, 1.0) ** _M1
    return ((_C1 + _C2 * y) / (1.0 + _C3 * y)) ** _M2


def pq_decode(e: np.ndarray) -> np.ndarray:
    p = np.clip(np.asarray(e, np.float64), 0.0, 1.0) ** (1.0 / _M2)
    return 10000.0 * (np.maximum(p - _C1, 0.0) / (_C2 - _C3 * p)) ** (1.0 / _M1)


def bt2390_eetf(nits: np.ndarray, master_peak: float, target_peak: float = 100.0, target_black: float = 0.0) -> np.ndarray:
    """ITU-R BT.2390 EETF (master black 0): nits on a `master_peak` display to nits on a `target_peak` one."""
    lw = pq_encode(master_peak)
    e1 = np.minimum(pq_encode(nits) / lw, 1.0)
    max_lum = pq_encode(target_peak) / lw
    min_lum = pq_encode(target_black) / lw
    ks = 1.5 * max_lum - 0.5
    t = (e1 - ks) / max(1.0 - ks, 1e-9)
    p = ((2 * t ** 3 - 3 * t ** 2 + 1) * ks + (t ** 3 - 2 * t ** 2 + t) * (1 - ks) + (-2 * t ** 3 + 3 * t ** 2) * max_lum)
    e2 = np.where(e1 < ks, e1, p)
    e3 = e2 + min_lum * (1.0 - e2) ** 4
    return pq_decode(e3 * lw)


def path_bt2390(lin709: np.ndarray, master_peak: float = 1000.0) -> np.ndarray:
    """Scene linear (Rec.709) -> display linear 0..1 on a 100-nit display: the PQ master's light (white at
    203 nits, clipped at the master's peak), tone mapped by max(R, G, B) so hues hold."""
    nits = np.clip(np.maximum(lin709, 0.0) * DIFFUSE_WHITE_NITS, 0.0, master_peak)
    m = np.max(nits, axis=-1, keepdims=True)
    mapped = bt2390_eetf(m, master_peak)
    ratio = np.where(m > 1e-6, mapped / np.maximum(m, 1e-6), 1.0)
    return np.clip(nits * ratio / 100.0, 0.0, 1.0).astype(np.float32)


# ---------------------------------------------------------------- OCIO (ACES)
OCIO_PATHS = {
    "aces1": ("studio-config-v2.2.0_aces-v1.3_ocio-v2.4", "Rec.1886 Rec.709 - Display", "ACES 1.0 - SDR Video"),
    "aces2": ("studio-config-v5.0.0_aces-v2.1_ocio-v2.6", "Rec.1886 Rec.709 - Display", "ACES 2.0 - SDR 100 nits (Rec.709)"),
}


@lru_cache(maxsize=None)
def _ocio_processor(name: str):
    import PyOpenColorIO as ocio
    config, display, view = OCIO_PATHS[name]
    cfg = ocio.Config.CreateFromBuiltinConfig(config)
    t = ocio.DisplayViewTransform(src="Linear Rec.709 (sRGB)", display=display, view=view)
    return cfg.getProcessor(t).getDefaultCPUProcessor()


def ocio_available(name: str) -> bool:
    try:
        _ocio_processor(name)
        return True
    except Exception:   # no PyOpenColorIO, or an OCIO without that built-in config
        return False


# ---------------------------------------------------------------- the paths
CURVE_PATHS = ("hable", "agx", "reinhard", "clip", "camera_log")
# Weights before availability: the real paths first, the stand-in curves at a third.
PATH_WEIGHTS = {"aces1": 0.12, "aces2": 0.12, "bt2390": 0.12, "lut": 0.36,
                "hable": 0.07, "agx": 0.06, "reinhard": 0.04, "clip": 0.05, "camera_log": 0.06}
MISSING_PATHS = {"resolve": "DaVinci Resolve's DRT has no public formula: needs a set of frames Resolve rendered."}


def available_paths(luts: dict | None = None) -> list[str]:
    out = [p for p in ("aces1", "aces2") if ocio_available(p)]
    out += ["bt2390", *CURVE_PATHS]
    # A vendor LUT is drawn only once it has passed pipeline/check_sdr_paths.py against the vendor's own render
    # and its entry says so ("checked": the report or date) (PR #109 review: presence alone used to be enough).
    out += [f"lut:{k}" for k, v in sorted((luts or {}).items()) if v.get("checked")]
    return out


def _weights(paths: list[str]) -> np.ndarray:
    n_lut = sum(p.startswith("lut:") for p in paths)
    w = [PATH_WEIGHTS["lut"] / n_lut if p.startswith("lut:") else PATH_WEIGHTS[p] for p in paths]
    w = np.asarray(w, np.float64)
    return w / w.sum()


def draw_grade(rng: np.random.Generator) -> dict:
    return {
        "lift": [round(float(v), 4) for v in rng.normal(0.0, 0.01, 3)],
        "gamma": [round(float(v), 4) for v in np.exp(rng.normal(0.0, 0.06, 3))],
        "gain": [round(float(v), 4) for v in np.exp(rng.normal(0.0, 0.05, 3))],
        "contrast": round(float(rng.uniform(0.85, 1.2)), 4),
        "saturation": round(float(rng.uniform(0.8, 1.2)), 4),
    }


def apply_grade(display: np.ndarray, g: dict) -> np.ndarray:
    """Display light 0..1 in, out: contrast about 0.18, lift / gamma / gain per channel, saturation."""
    x = np.clip(display, 0.0, 1.0)
    x = 0.18 * (np.maximum(x, 1e-6) / 0.18) ** g["contrast"]
    lift, gamma, gain = (np.asarray(g[k], np.float32) for k in ("lift", "gamma", "gain"))
    x = np.clip(x * gain + lift * (1.0 - x), 0.0, 1.0) ** (1.0 / gamma)
    grey = x @ np.array([0.2126, 0.7152, 0.0722], np.float32)
    x = grey[..., None] + g["saturation"] * (x - grey[..., None])
    return np.clip(x, 0.0, 1.0).astype(np.float32)


def draw_render(rng: np.random.Generator, luts: dict | None = None, ev_jitter: float = EV_JITTER,
                grade_probability: float = 0.5, codec_probability: float = 0.6,
                encoders: list[str] | None = None, paths: list[str] | None = None) -> dict:
    """One recipe for a shot (a clip is graded and delivered once)."""
    pool = paths if paths is not None else available_paths(luts)
    path = str(rng.choice(pool, p=_weights(pool)))
    params: dict = {}
    if path == "bt2390":
        params["master_peak"] = float(rng.choice([1000.0, 1000.0, 4000.0]))
    elif path in CURVE_PATHS:
        params.update({"white": round(float(rng.uniform(4.0, 16.0)), 3), "contrast": round(float(rng.uniform(0.8, 1.25)), 4)})
    elif path.startswith("lut:"):
        entry = (luts or {})[path[4:]]
        params.update({k: entry[k] for k in ("file", "encoding", "gamut") if k in entry})
        params["output_range"] = entry.get("output_range", "full")
    return {
        "render_version": RENDER_VERSION,
        "path": path,
        "params": params,
        "render_ev": round(float(rng.uniform(-ev_jitter, ev_jitter)), 4),
        "grade": draw_grade(rng) if rng.random() < grade_probability else None,
        # The CG curves were usually viewed and written as sRGB; everything else is video (BT.1886, 2.4).
        "oetf": ("srgb" if path in ("hable", "agx", "reinhard") and rng.random() < 0.7 else "bt1886"),
        "damage": damage_mod.draw_damage(rng, encoders=encoders, codec_probability=codec_probability),
    }


def _encode(display: np.ndarray, oetf: str) -> np.ndarray:
    if oetf == "srgb":
        return sdr_render._srgb_oetf(display)
    return np.power(np.clip(display, 0.0, 1.0), 1.0 / 2.4).astype(np.float32)   # BT.1886 inverse, black 0


# The app's source curve (core/source_curve.hpp ids) each path's SDR is closest to: the label a curve-estimating
# model learns ("source_curve" in the records). mix:v1 curves keep their names.
SOURCE_CURVE = {"aces1": "aces", "aces2": "aces", "bt2390": "bt1886_shoulder", "resolve": "bt1886_shoulder"}


def sdr_encoding_of(recipe: dict | None, default: str = "srgb") -> str:
    """The display encoding the SDR codes actually carry (PR #109 review): a mix:v2 recipe draws its own OETF
    ("bt1886" for most video paths, "srgb" for most CG curves); mix:v1 and no recipe stay sRGB."""
    return str((recipe or {}).get("oetf") or default)


def lut_fingerprint(luts: dict | None) -> dict:
    """{id: sha256 of the .cube file and its settings}, so a resumed corpus notices a replaced or re-set LUT
    (PR #109 review: the id list alone did not)."""
    import hashlib
    out = {}
    for k, v in sorted((luts or {}).items()):
        h = hashlib.sha256()
        try:
            h.update(Path(v.get("file", "")).read_bytes())
        except OSError:
            h.update(b"<missing>")
        h.update(json.dumps({kk: vv for kk, vv in v.items() if kk != "file"}, sort_keys=True).encode())
        out[k] = h.hexdigest()
    return out


def source_curve_of(recipe: dict) -> str:
    path = recipe.get("path") or recipe.get("curve") or "aces"
    if path.startswith("lut:"):
        return "camera_log"
    return SOURCE_CURVE.get(path, path)


def codec_of(recipe: dict) -> str:
    return recipe.get("codec") or (recipe.get("damage") or {}).get("codec", "none")


def render_codes(linear: np.ndarray, recipe: dict, nominal_ev: float = 0.0, primaries: str = "rec709") -> np.ndarray:
    """Scene linear -> encoded SDR 0..1 (float, before 8 bits and damage)."""
    lin = np.maximum(np.asarray(linear, np.float32), 0.0)
    if primaries != "rec709":
        lin = _mat(lin, rgb_to_rgb(primaries, "rec709"))   # out-of-gamut colours go negative, as a camera's would
    lin = lin * np.float32(2.0 ** (nominal_ev + recipe["render_ev"]))
    path, prm = recipe["path"], recipe.get("params", {})
    if path in OCIO_PATHS:
        img = np.ascontiguousarray(lin, np.float32).copy()
        _ocio_processor(path).applyRGB(img)              # display-encoded (BT.1886) already
        encoded = np.clip(img, 0.0, 1.0)
        if recipe.get("grade"):
            encoded = _encode(apply_grade(encoded ** 2.4, recipe["grade"]), "bt1886")
        return encoded.astype(np.float32)
    if path.startswith("lut:"):
        cam = _mat(lin, rgb_to_rgb("rec709", prm["gamut"]))
        coded = _lut(prm["file"]).apply(LOG_ENCODINGS[prm["encoding"]](cam))
        if prm.get("output_range") == "video":
            coded = (coded * 1023.0 - 64.0) / 876.0
        encoded = np.clip(coded, 0.0, 1.0)
        if recipe.get("grade"):
            encoded = _encode(apply_grade(encoded ** 2.4, recipe["grade"]), "bt1886")
        return encoded.astype(np.float32)
    if path == "bt2390":
        display = path_bt2390(lin, float(prm.get("master_peak", 1000.0)))
    elif path in CURVE_PATHS:
        display = sdr_render.CURVES[path](np.maximum(lin, 0.0), white=prm.get("white", 11.2), contrast=prm.get("contrast", 1.0))
    else:
        raise ValueError(f"unknown SDR path {path!r}")
    if recipe.get("grade"):
        display = apply_grade(display, recipe["grade"])
    return _encode(display, recipe.get("oetf", "bt1886"))


def apply_render(linear: np.ndarray, recipe: dict, nominal_ev: float = 0.0, primaries: str = "rec709") -> np.ndarray:
    """Scene linear (H, W, 3) -> the damaged 8-bit SDR, by the recipe."""
    codes = render_codes(linear, recipe, nominal_ev, primaries)
    rgb8 = np.clip(np.rint(codes * 255.0), 0, 255).astype(np.uint8)
    return damage_mod.apply_damage(rgb8, recipe.get("damage") or {})


def render_mix(linear: np.ndarray, rng: np.random.Generator, nominal_ev: float = 0.0, luts: dict | None = None,
               primaries: str = "rec709", **draw_kwargs) -> tuple[np.ndarray, dict]:
    recipe = draw_render(rng, luts=luts, **draw_kwargs)
    return apply_render(linear, recipe, nominal_ev, primaries), recipe
