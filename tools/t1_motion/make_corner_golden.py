"""Writes the golden that native/tests/test_corner_track.cpp holds the C++ corner tracker to: three synthetic 8-bit
frames and what OpenCV's goodFeaturesToTrack, calcOpticalFlowPyrLK and findHomography make of them, with the settings of
Step 26d's H_feat (tools/step26d/motion_confidence.py). Run once; it never overwrites.

    python tools/t1_motion/make_corner_golden.py [--out native/tests/golden/corner_track]
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[2]
W, H = 320, 180
SETTINGS = {"corners": [800, 0.005, 6], "window": 21, "max_level": 4, "back_max_px": 0.5, "ransac_px": 1.0}


def scene(seed: int) -> np.ndarray:
    """Smooth shading, shapes with corners and edges, a little noise."""
    r = np.random.default_rng(seed)
    a = cv2.GaussianBlur(r.normal(0, 1, (H, W)).astype(np.float32), (0, 0), 5)
    a = (a - a.min()) / (a.max() - a.min()) * 160 + 40
    for _ in range(70):
        x, y, c = int(r.integers(0, W)), int(r.integers(0, H)), float(r.integers(0, 255))
        if r.random() < 0.5:
            cv2.rectangle(a, (x, y), (x + int(r.integers(4, 30)), y + int(r.integers(4, 30))), c, -1)
        else:
            cv2.circle(a, (x, y), int(r.integers(3, 14)), c, -1)
    a = cv2.GaussianBlur(a, (0, 0), 0.8) + r.normal(0, 1.0, (H, W))
    return np.clip(np.round(a), 0, 255).astype(np.uint8)


def homography(dx, dy, deg=0.0, scale=1.0, px=0.0) -> np.ndarray:
    t = np.deg2rad(deg)
    c, s = scale * np.cos(t), scale * np.sin(t)
    cx, cy = W / 2, H / 2
    A = np.array([[c, -s, cx - c * cx + s * cy + dx], [s, c, cy - s * cx - c * cy + dy], [px, 0, 1]])
    return A / A[2, 2]


def flat(a) -> list:
    return np.asarray(a, np.float64).reshape(-1).tolist()


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default=str(REPO / "native" / "tests" / "golden" / "corner_track"))
    a = ap.parse_args(argv)
    out = Path(a.out)
    if (out / "index.json").exists():
        print(f"{out} already holds a golden: not overwritten", file=sys.stderr)
        return 1
    out.mkdir(parents=True, exist_ok=True)
    n_max, quality, dist = SETTINGS["corners"]
    win, lvl = (SETTINGS["window"],) * 2, SETTINGS["max_level"]
    ga = scene(11)
    np.save(out / "frame_a.npy", ga)
    p = cv2.goodFeaturesToTrack(ga, n_max, quality, dist)
    index = {"generator": "tools/t1_motion/make_corner_golden.py", "opencv": cv2.__version__,
             "settings": SETTINGS, "width": W, "height": H, "frame_a": "frame_a.npy",
             "corners": flat(p), "cases": {}}
    moves = {"move": homography(-5.5, 3.25, 0.6, 1.012, 2e-5), "pan": homography(35.3, -9.6)}
    for name, Ht in moves.items():
        gb = cv2.warpPerspective(ga, Ht, (W, H), flags=cv2.INTER_LINEAR, borderMode=cv2.BORDER_REFLECT)
        np.save(out / f"frame_{name}.npy", gb)
        q, st, _ = cv2.calcOpticalFlowPyrLK(ga, gb, p, None, winSize=win, maxLevel=lvl)
        pb, st2, _ = cv2.calcOpticalFlowPyrLK(gb, ga, q, None, winSize=win, maxLevel=lvl)
        kept = (st[:, 0] == 1) & (st2[:, 0] == 1) & (np.linalg.norm((pb - p)[:, 0], axis=1) < SETTINGS["back_max_px"])
        Hf, _ = cv2.findHomography(p[kept], q[kept], cv2.RANSAC, SETTINGS["ransac_px"])
        index["cases"][name] = {"frame": f"frame_{name}.npy", "truth": flat(Ht), "tracks": flat(q),
                                "status": st[:, 0].astype(int).tolist(), "kept": kept.astype(int).tolist(),
                                "h_feat": flat(Hf)}
        if name == "move":
            # RANSAC on its own: the kept matches with a quarter of them moved by up to 30 px.
            src = p[kept].reshape(-1, 2).astype(np.float32)
            dst = q[kept].reshape(-1, 2).astype(np.float32).copy()
            r = np.random.default_rng(5)
            bad = r.choice(len(dst), len(dst) // 4, replace=False)
            dst[bad] += r.uniform(-30, 30, (len(bad), 2)).astype(np.float32)
            Hr, mask = cv2.findHomography(src, dst, cv2.RANSAC, SETTINGS["ransac_px"])
            index["ransac"] = {"src": flat(src), "dst": flat(dst), "h": flat(Hr), "inliers": int(mask.sum())}
    (out / "index.json").write_text(json.dumps(index), encoding="utf-8")
    print(f"wrote {out}: {len(p)} corners; " + ", ".join(
        f"{k}: {sum(v['kept'])} kept" for k, v in index["cases"].items()))
    return 0


if __name__ == "__main__":
    sys.exit(main())
