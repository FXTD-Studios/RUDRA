"""T1: core's corner tracker (native/core/src/corner_track.cpp; RESULTS.md sections 11 to 13), called through ctypes
with the C entry points in tools/t1_motion/cpp. The library is built with g++ on first use into tmp/t1_corner/, named
by a hash of its sources and flags, so a changed source gets a new library and nothing is overwritten.

    import corner_cpp as cc
    H, share = cc.h_corner(g_t, g_k)        # as tools/step26d/motion_confidence.py h_feat
    pts = cc.corners(g)                     # as cv2.goodFeaturesToTrack(g, 800, 0.005, 6)
    q, ok = cc.track(g_a, g_b, pts)         # as cv2.calcOpticalFlowPyrLK(g_a, g_b, pts, None, (21, 21), 4)
    H, mask = cc.ransac(src, dst)           # as cv2.findHomography(src, dst, cv2.RANSAC, 1.0)
"""
from __future__ import annotations

import ctypes
import hashlib
import os
import shutil
import subprocess
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
CORE = REPO / "native" / "core"
CAPI = HERE / "cpp" / "corner_track_capi.cpp"
CORE_SRC = CORE / "src" / "corner_track.cpp"
SOURCES = (CORE / "include" / "rudra" / "core" / "corner_track.hpp", CORE_SRC, CORE / "src" / "parallel.hpp", CAPI)
FLAGS = ["-std=c++20", "-O2", "-fPIC", "-shared", "-pthread", "-ffp-contract=off", "-Wall", "-Wextra",
         f"-I{CORE / 'include'}"]
BUILD = Path(os.environ.get("RUDRA_T1_BUILD", REPO / "tmp" / "t1_corner"))

_LIB = None


def library_path() -> Path:
    h = hashlib.sha256(" ".join(FLAGS[:-1]).encode())   # the include path itself is not hashed
    for s in SOURCES:
        h.update(s.read_bytes())
    return BUILD / f"libt1_corner_{h.hexdigest()[:12]}.so"


def compiler() -> str | None:
    return shutil.which(os.environ.get("CXX", "g++"))


def lib():
    global _LIB
    if _LIB is None:
        path = library_path()
        if not path.exists():
            cxx = compiler()
            if cxx is None:
                raise RuntimeError("no C++ compiler (g++) to build the T1d corner tracker")
            path.parent.mkdir(parents=True, exist_ok=True)
            subprocess.run([cxx, *FLAGS, "-o", str(path), str(CORE_SRC), str(CAPI)], check=True)
        L = ctypes.CDLL(str(path))
        u8p, f32p, f64p = (np.ctypeslib.ndpointer(t, flags="C_CONTIGUOUS") for t in (np.uint8, np.float32, np.float64))
        i = ctypes.c_int
        L.t1_corners.argtypes = [u8p, i, i, i, f32p, i]
        L.t1_corners.restype = i
        L.t1_track.argtypes = [u8p, u8p, i, i, i, f32p, i, f32p, u8p]
        L.t1_track.restype = None
        L.t1_ransac.argtypes = [f32p, f32p, i, f64p, u8p]
        L.t1_ransac.restype = i
        L.t1_corner_homography.argtypes = [u8p, u8p, i, i, i, f64p, f64p]
        L.t1_corner_homography.restype = i
        _LIB = L
    return _LIB


def _grey(g: np.ndarray) -> np.ndarray:
    g = np.ascontiguousarray(g)
    if g.dtype != np.uint8 or g.ndim != 2:
        raise ValueError("an 8-bit grey frame is expected")
    return g


def corners(g: np.ndarray, cap: int = 800) -> np.ndarray:
    g = _grey(g)
    xy = np.zeros((cap, 2), np.float32)
    n = lib().t1_corners(g, g.shape[1], g.shape[0], g.strides[0], xy, cap)
    return xy[:min(n, cap)]


def track(a: np.ndarray, b: np.ndarray, pts: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    a, b = _grey(a), _grey(b)
    p = np.ascontiguousarray(np.asarray(pts, np.float32).reshape(-1, 2))
    out = np.zeros_like(p)
    ok = np.zeros(len(p), np.uint8)
    lib().t1_track(a, b, a.shape[1], a.shape[0], a.strides[0], p, len(p), out, ok)
    return out, ok.astype(bool)


def ransac(src: np.ndarray, dst: np.ndarray):
    s = np.ascontiguousarray(np.asarray(src, np.float32).reshape(-1, 2))
    d = np.ascontiguousarray(np.asarray(dst, np.float32).reshape(-1, 2))
    H = np.zeros(9, np.float64)
    mask = np.zeros(len(s), np.uint8)
    if lib().t1_ransac(s, d, len(s), H, mask) <= 0:
        return None, None
    return H.reshape(3, 3), mask.astype(bool)


def h_corner(g_t: np.ndarray, g_k: np.ndarray):
    """Homography t -> k as H_feat computes it; (H, inlier share) or (None, 0.0)."""
    a, b = _grey(g_t), _grey(g_k)
    if a.shape != b.shape:
        raise ValueError("frames differ in size")
    H = np.zeros(9, np.float64)
    share = np.zeros(1, np.float64)
    if not lib().t1_corner_homography(a, b, a.shape[1], a.shape[0], a.strides[0], H, share):
        return None, 0.0
    return H.reshape(3, 3), float(share[0])
