"""1.5 Step 8: the damage an SDR picks up between the grade and RUDRA.

Real SDR is not the clean 8-bit render a curve makes: it was resized for
delivery, sharpened by a camera or an editor, and squeezed through H.264 or
HEVC at 4:2:0 at whatever bitrate the platform allowed. ``draw_damage`` draws
one of those chains (a whole shot shares one, like a real deliverable) and
``apply_damage`` runs it on an 8-bit frame, which stays the size it was so the
pair stays aligned with its HDR target. Everything drawn is a plain dict that
goes into the pair's metadata.

Torch-free: numpy + OpenCV + (for video codecs) ffmpeg. Deterministic for a
given ``np.random.Generator``; the codecs themselves are deterministic too.
"""
from __future__ import annotations

import shutil
import subprocess
import tempfile
from pathlib import Path

import numpy as np

DAMAGE_VERSION = "damage:v1"

# A delivery's resize: down to this share of the size and back up (an upscale of a smaller master).
RESIZE_SCALES = (1.0, 1.0, 0.75, 2.0 / 3.0, 0.5)
# Bits per pixel per frame for the video codecs: 0.03 is a heavily squeezed stream (about 1.5 Mbit/s
# at 1080p24), 0.25 a broadcast-grade one (about 12 Mbit/s).
VIDEO_BPP_RANGE = (0.03, 0.25)


def available_encoders() -> list[str]:
    if not shutil.which("ffmpeg"):
        return []
    out = subprocess.run(["ffmpeg", "-hide_banner", "-encoders"], capture_output=True, text=True).stdout
    return [n for n in ("libx264", "libx265") if f" {n} " in out]


def draw_damage(rng: np.random.Generator, encoders: list[str] | None = None,
                codec_probability: float = 0.6) -> dict:
    d = {
        "damage_version": DAMAGE_VERSION,
        "resize": float(rng.choice(RESIZE_SCALES)),
        "resize_filter": str(rng.choice(["area", "bicubic", "lanczos"])),
        "sharpen": round(float(rng.choice([0.0, 0.0, rng.uniform(0.2, 1.0)])), 3),
        "sharpen_radius": round(float(rng.uniform(0.8, 2.0)), 3),
        "codec": "none",
        "bpp": None,
        "quality": None,
    }
    pool = ["jpeg"] + list(available_encoders() if encoders is None else encoders)
    if rng.random() < codec_probability and pool:
        d["codec"] = str(rng.choice(pool))
        if d["codec"] == "jpeg":
            d["quality"] = int(rng.integers(45, 93))
        else:
            lo, hi = VIDEO_BPP_RANGE
            d["bpp"] = round(float(np.exp(rng.uniform(np.log(lo), np.log(hi)))), 4)   # log-uniform
    return d


_INTERP = {"area": 3, "bicubic": 2, "lanczos": 4}   # cv2.INTER_AREA / INTER_CUBIC / INTER_LANCZOS4


def _resize(rgb8: np.ndarray, scale: float, filt: str) -> np.ndarray:
    import cv2
    if scale >= 0.999:
        return rgb8
    h, w = rgb8.shape[:2]
    sw, sh = max(2, int(round(w * scale))), max(2, int(round(h * scale)))
    small = cv2.resize(rgb8, (sw, sh), interpolation=_INTERP.get(filt, 3))
    up = 2 if filt == "area" else _INTERP.get(filt, 2)   # INTER_AREA is a downscaler: up with bicubic
    return cv2.resize(small, (w, h), interpolation=up)


def _sharpen(rgb8: np.ndarray, amount: float, radius: float) -> np.ndarray:
    import cv2
    if amount <= 0.0:
        return rgb8
    f = rgb8.astype(np.float32)
    blur = cv2.GaussianBlur(f, (0, 0), radius)
    return np.clip(np.rint(f + amount * (f - blur)), 0, 255).astype(np.uint8)


def _jpeg(rgb8: np.ndarray, quality: int) -> np.ndarray:
    import cv2
    ok, buf = cv2.imencode(".jpg", rgb8[..., ::-1], [cv2.IMWRITE_JPEG_QUALITY, int(quality)])
    return cv2.imdecode(buf, cv2.IMREAD_COLOR)[..., ::-1].copy() if ok else rgb8


def _video(rgb8: np.ndarray, encoder: str, bpp: float) -> np.ndarray:
    """One frame through a real 4:2:0 encoder at a bitrate (bits per pixel at 24 fps) and back."""
    import cv2
    h, w = rgb8.shape[:2]
    frame = np.pad(rgb8, ((0, h % 2), (0, w % 2), (0, 0)), mode="edge")
    kbps = max(50, int(round(bpp * frame.shape[0] * frame.shape[1] * 24 / 1000.0)))
    with tempfile.TemporaryDirectory() as tmp:
        src, dst, back = Path(tmp) / "in.png", Path(tmp) / "out.mkv", Path(tmp) / "out.png"
        cv2.imwrite(str(src), frame[..., ::-1])
        extra = ["-x265-params", "log-level=error"] if encoder == "libx265" else []
        enc = ["ffmpeg", "-y", "-v", "error", "-i", str(src), "-c:v", encoder, "-b:v", f"{kbps}k",
               "-maxrate", f"{kbps}k", "-bufsize", f"{2 * kbps}k", *extra, "-pix_fmt", "yuv420p",
               "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-frames:v", "1", str(dst)]
        dec = ["ffmpeg", "-y", "-v", "error", "-i", str(dst), "-frames:v", "1", str(back)]
        # PR #109 review: a failed round trip is an error, never a pair saved as if the codec had been applied.
        for cmd in (enc, dec):
            r = subprocess.run(cmd, capture_output=True)
            if r.returncode != 0:
                raise RuntimeError(f"{encoder} round trip failed: {r.stderr.decode(errors='replace').strip()[:300]}")
        out = cv2.imread(str(back), cv2.IMREAD_COLOR)
        if out is None:
            raise RuntimeError(f"{encoder} round trip wrote no readable frame")
        return out[:h, :w, ::-1].copy()


def apply_damage(rgb8: np.ndarray, d: dict) -> np.ndarray:
    """Resize (down and back up), sharpen, then the codec; the frame keeps its size."""
    out = _resize(rgb8, float(d.get("resize", 1.0)), str(d.get("resize_filter", "area")))
    out = _sharpen(out, float(d.get("sharpen", 0.0)), float(d.get("sharpen_radius", 1.0)))
    codec = d.get("codec", "none")
    if codec == "jpeg":
        out = _jpeg(out, int(d["quality"]))
    elif codec in ("libx264", "libx265"):
        out = _video(out, codec, float(d["bpp"]))
    return out
