"""T2's semi-synthetic ground truth (reports/t2_validity/RESULTS.md, section 0): the `val` clips of the HDRI camera
moves (rudra_1_5_mix2/moves), each with one opaque mover pasted in, built deterministically from the clip's id.

The background's true motion comes from the renderer's poses (pipeline/render_hdri_moves.py): a pinhole camera turning
inside a panorama, so frame t's pixel x is at H_true = K_k R_k^T R_t K_t^-1 x in frame k. The mover is a textured
patch from another val clip in a soft ellipse, moving at its own constant velocity. In half the clips the patch holds
clipped highlights.

    clips = val_clips()                     # rows of moves/video_manifest_split.jsonl, split "val"
    half_of(clip["scene_id"])               # "pilot" or "score" (fixed at registration)
    shot = build(clip)                      # codes (960 x 540 RGB), the mover's alpha per frame, poses
    truth = valid_truth(shot, t, k, H_est)  # half size: whether the observation T2 uses is the same scene point
"""
from __future__ import annotations

import hashlib
import json
import math
import os
from pathlib import Path

import cv2
import numpy as np

MNT = os.path.expanduser("~/mnt")
WIN = "G:\\datasets\\corpora\\rudra_1_5_mix2"
MOVES = MNT + "/rudra_1_5_mix2/moves"
W, H = 960, 540
VERSION = 1


def local(p: str) -> str:
    return p.replace(WIN, MNT + "/rudra_1_5_mix2").replace("\\", "/")


def val_clips() -> list[dict]:
    return split_clips("val")


def split_clips(split: str) -> list[dict]:
    rows = [json.loads(l) for l in open(MOVES + "/video_manifest_split.jsonl", encoding="utf-8")]
    return [r for r in rows if r["split"] == split]


def _scenes_by(tag: str, exclude: set) -> list[str]:
    train = split_clips("train")
    return sorted({r["scene_id"] for r in train} - exclude,
                  key=lambda sc: hashlib.sha256(f"{tag}:{sc}".encode()).hexdigest())


def t1e_score_scenes() -> set:
    """T1e's 24 score scenes (tools/t1_motion/movers_check.py, which this mirrors)."""
    return set(_scenes_by("t1e-score", {c["scene_id"] for c in t2b_score_clips()})[:24])


def t2c_score_clips() -> list[dict]:
    """T2c's score set (RESULTS.md section 7): 24 train scenes by sha256("t2c-score:" + scene), leaving out T2b's
    and T1e's score scenes; both clips of each."""
    taken = {c["scene_id"] for c in t2b_score_clips()} | t1e_score_scenes()
    pick = set(_scenes_by("t2c-score", taken)[:24])
    return [r for r in split_clips("train") if r["scene_id"] in pick]


def t2b_score_clips() -> list[dict]:
    """T2b's score set (RESULTS.md section 3): the 24 train scenes with the smallest sha256("t2b-score:" + scene),
    both clips of each."""
    train = split_clips("train")
    scenes = sorted({r["scene_id"] for r in train}, key=lambda sc: hashlib.sha256(f"t2b-score:{sc}".encode()).hexdigest())
    pick = set(scenes[:24])
    return [r for r in train if r["scene_id"] in pick]


def half_of(scene_id: str) -> str:
    """The registered split: sha256(scene_id) even -> pilot, odd -> score."""
    return "pilot" if int(hashlib.sha256(scene_id.encode()).hexdigest(), 16) % 2 == 0 else "score"


def _read(path: str) -> np.ndarray:
    bgr = cv2.imread(local(path), cv2.IMREAD_COLOR)
    if bgr is None:
        raise FileNotFoundError(path)
    return cv2.resize(cv2.cvtColor(bgr, cv2.COLOR_BGR2RGB), (W, H), interpolation=cv2.INTER_AREA)


def pose(path: str) -> dict:
    stem = os.path.basename(local(path))[:-4]
    return json.load(open(f"{MOVES}/meta/{stem}.json", encoding="utf-8"))["pose"]


def _rot(yaw, pitch, roll) -> np.ndarray:
    y, p, r = (math.radians(v) for v in (yaw, pitch, roll))
    ry = np.array([[math.cos(y), 0, math.sin(y)], [0, 1, 0], [-math.sin(y), 0, math.cos(y)]])
    rx = np.array([[1, 0, 0], [0, math.cos(p), -math.sin(p)], [0, math.sin(p), math.cos(p)]])
    rz = np.array([[math.cos(r), -math.sin(r), 0], [math.sin(r), math.cos(r), 0], [0, 0, 1]])
    return ry @ rx @ rz


def _K(hfov: float, w: int, h: int) -> np.ndarray:
    f = (w / 2) / math.tan(math.radians(hfov) / 2)
    return np.array([[f, 0, w / 2 - 0.5], [0, -f, h / 2 - 0.5], [0, 0, 1.0]])


def h_true(p_t: dict, p_k: dict, w: int, h: int) -> np.ndarray:
    """Frame t's pixel -> frame k's pixel for a w x h rendering of the same camera."""
    Ht = _K(p_k["hfov"], w, h) @ _rot(p_k["yaw"], p_k["pitch"], p_k["roll"]).T @ \
        _rot(p_t["yaw"], p_t["pitch"], p_t["roll"]) @ np.linalg.inv(_K(p_t["hfov"], w, h))
    return Ht / Ht[2, 2]


def _patch_source(rng: np.random.Generator, clips: list[dict], scene: str, want_clipped: bool, size: int):
    """A size x size window of another scene's middle frame: with clipped highlights (>= 10 % of it at 250 or more in
    some channel) when asked and one exists, else a textured one."""
    others = [c for c in clips if c["scene_id"] != scene]
    order = rng.permutation(len(others))
    for i in order[:12]:
        img = _read(others[int(i)]["sdr_frames"][4])
        clip = (img.max(-1) >= 250).astype(np.float32)
        luma = img.astype(np.float32).mean(-1)
        best = None
        for y in range(0, H - size, 24):
            for x in range(0, W - size, 24):
                share = float(clip[y:y + size, x:x + size].mean())
                tex = float(luma[y:y + size, x:x + size].std())
                score = share if want_clipped else tex
                ok = (share >= 0.10 and share <= 0.6) if want_clipped else tex >= 20
                if ok and (best is None or score > best[0]):
                    best = (score, x, y)
        if best is not None:
            _, x, y = best
            return img[y:y + size, x:x + size].copy(), others[int(i)]["clip_id"], (x, y), bool(want_clipped)
    img = _read(others[int(order[0])]["sdr_frames"][4])
    return img[:size, :size].copy(), others[int(order[0])]["clip_id"], (0, 0), False


def build(clip: dict, clips: list[dict] | None = None) -> dict:
    clips = clips if clips is not None else val_clips()
    seed = int(hashlib.sha256(f"t2-movers-v{VERSION}:{clip['clip_id']}".encode()).hexdigest()[:8], 16)
    rng = np.random.default_rng(seed)
    want_clipped = bool(seed % 2)
    a = float(rng.uniform(40, 100))                 # semi-axes at 960 wide
    b = float(rng.uniform(0.5, 1.0) * a)
    theta = float(rng.uniform(0, math.pi))
    size = int(2 * math.ceil(a) + 6)
    patch, src_clip, src_xy, has_clip = _patch_source(rng, clips, clip["scene_id"], want_clipped, size)
    speed = float(rng.uniform(6, 40))               # px a frame at 960 wide: 3 to 20 at half size
    phi = float(rng.uniform(0, 2 * math.pi))
    vx, vy = speed * math.cos(phi), speed * math.sin(phi)
    cx0, cy0 = float(rng.uniform(a, W - a)), float(rng.uniform(a, H - a))
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32) - (size - 1) / 2
    xr = xx * math.cos(theta) + yy * math.sin(theta)
    yr = -xx * math.sin(theta) + yy * math.cos(theta)
    r = np.sqrt((xr / a) ** 2 + (yr / b) ** 2)
    alpha_p = np.clip((1 - r) * min(a, b) + 0.5, 0, 1).astype(np.float32)     # about a 1 px soft edge
    frames, alphas, poses = [], [], []
    n = len(clip["sdr_frames"])
    for i, path in enumerate(clip["sdr_frames"]):
        img = _read(path).astype(np.float32)
        cx, cy = cx0 + vx * (i - (n - 1) / 2), cy0 + vy * (i - (n - 1) / 2)
        M = np.float32([[1, 0, cx - (size - 1) / 2], [0, 1, cy - (size - 1) / 2]])
        al = cv2.warpAffine(alpha_p, M, (W, H), flags=cv2.INTER_LINEAR, borderValue=0)
        pc = cv2.warpAffine(patch.astype(np.float32), M, (W, H), flags=cv2.INTER_LINEAR, borderValue=0)
        img = al[..., None] * pc + (1 - al[..., None]) * img
        frames.append(np.clip(np.round(img), 0, 255).astype(np.uint8))
        alphas.append(al)
        poses.append(pose(path))
    return {"id": clip["clip_id"], "scene": clip["scene_id"], "codes": frames, "alpha": alphas, "poses": poses,
            "mover": {"version": VERSION, "seed": seed, "a": a, "b": b, "theta": theta, "speed_px_960": speed,
                      "phi": phi, "source": src_clip, "source_xy": src_xy, "clipped_patch": has_clip}}


def touched_half(alpha: np.ndarray) -> np.ndarray:
    """Half size: any coverage by the mover."""
    return cv2.resize(alpha, (W // 2, H // 2), interpolation=cv2.INTER_AREA) > 0.01


def _grid(h: int, w: int):
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float64)
    return xx, yy


def _apply(Hm: np.ndarray, xx, yy):
    Z = Hm[2, 0] * xx + Hm[2, 1] * yy + Hm[2, 2]
    return (((Hm[0, 0] * xx + Hm[0, 1] * yy + Hm[0, 2]) / Z).astype(np.float32),
            ((Hm[1, 0] * xx + Hm[1, 1] * yy + Hm[1, 2]) / Z).astype(np.float32))


def alpha_half(alpha: np.ndarray) -> np.ndarray:
    return cv2.resize(alpha, (W // 2, H // 2), interpolation=cv2.INTER_AREA)


def valid_truth_registered(shot: dict, t: int, k: int) -> tuple[np.ndarray, np.ndarray]:
    """Section 0's truth as registered: H_true lands inside k with a 1 px margin, and the mover touches neither x in t
    nor H_true(x) in k. It judges the observation at H_true(x), not the one T2 uses (section 1 explains)."""
    w, h = W // 2, H // 2
    Ht = h_true(shot["poses"][t], shot["poses"][k], w, h)
    X, Y = _apply(Ht, *_grid(h, w))
    inside = (X >= 1) & (X <= w - 2) & (Y >= 1) & (Y <= h - 2)
    tk = cv2.dilate(touched_half(shot["alpha"][k]).astype(np.uint8), np.ones((3, 3), np.uint8))
    at_k = cv2.remap(tk, X, Y, cv2.INTER_NEAREST, borderMode=cv2.BORDER_CONSTANT, borderValue=1) > 0
    return inside & ~touched_half(shot["alpha"][t]) & ~at_k, Ht


def mover_shift(shot: dict, t: int, k: int) -> tuple[float, float]:
    """The mover's displacement from frame t to frame k at half size (it moves in screen space)."""
    m = shot["mover"]
    v = m["speed_px_960"] / 2
    return v * math.cos(m["phi"]) * (k - t), v * math.sin(m["phi"]) * (k - t)


def valid_truth(shot: dict, t: int, k: int, H_est: np.ndarray | None, eps: float = 0.5, maps=None):
    """Half size: whether the observation T2 uses (k at H_est(x)) is the same scene point as x in t, within eps px.
    Background (the mover not touching x): its point is at H_true(x) in k, inside with a 1 px margin and not touched
    by the mover there. Mover (fully covering x, and its point fully covered in k): its point moved by the mover's
    shift. The mover's soft edge is never valid. Returns (valid, related to the mover, H_true)."""
    w, h = W // 2, H // 2
    Ht = h_true(shot["poses"][t], shot["poses"][k], w, h)
    xx, yy = _grid(h, w)
    Xb, Yb = _apply(Ht, xx, yy)
    a_t, a_k = alpha_half(shot["alpha"][t]), alpha_half(shot["alpha"][k])
    tk = cv2.dilate((a_k > 0.01).astype(np.uint8), np.ones((3, 3), np.uint8))
    touched_kb = cv2.remap(tk, Xb, Yb, cv2.INTER_NEAREST, borderMode=cv2.BORDER_CONSTANT, borderValue=1) > 0
    inside_b = (Xb >= 1) & (Xb <= w - 2) & (Yb >= 1) & (Yb <= h - 2)
    related = (a_t > 0.01) | (inside_b & touched_kb)
    if H_est is None:
        return np.zeros((h, w), bool), related, Ht
    Xq, Yq = maps if maps is not None else _apply(H_est, xx, yy)   # where T2 reads k (T2b: the refined map)
    bg = (a_t <= 0.01) & inside_b & ~touched_kb & (np.hypot(Xq - Xb, Yq - Yb) <= eps)
    dx, dy = mover_shift(shot, t, k)
    Xm, Ym = (xx + dx).astype(np.float32), (yy + dy).astype(np.float32)
    inside_m = (Xm >= 1) & (Xm <= w - 2) & (Ym >= 1) & (Ym <= h - 2)
    a_km = cv2.remap(a_k, Xm, Ym, cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT, borderValue=0)
    mov = (a_t >= 0.99) & inside_m & (a_km >= 0.99) & (np.hypot(Xq - Xm, Yq - Ym) <= eps)
    return bg | mov, related, Ht
