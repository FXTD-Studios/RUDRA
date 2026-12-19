"""H51 offline motion evidence from reciprocal matches in decoded SDR."""
from pathlib import Path
import sys

import cv2
import numpy as np

from tools.h0 import h43_assist, h50_shot
from tools.h0.h49_cache import cache

REG = h50_shot.REG.with_name("h51_motion_1_5.json")
CANDIDATES = ("track", "sparse")
ARMS = ("shot", *CANDIDATES)
OFFSETS = [(0, 0)] + [(s * dy, s * dx) for s in range(1, 5)
                      for dy in (-1, 0, 1) for dx in (-1, 0, 1) if dx or dy]


def match(previous, current):
    """Return relative improvement of forward matches that also match back."""
    height, width = previous.shape
    if current.shape != previous.shape:
        raise ValueError("Mismatched luma planes")
    quality = np.zeros_like(previous, dtype=np.float32)
    if min(height, width) < 7:
        return quality
    best = [np.full(previous.shape, np.inf, np.float32) for _ in range(2)]
    index = [np.zeros(previous.shape, np.uint8) for _ in range(2)]
    for i, (dy, dx) in enumerate(OFFSETS):
        if height - abs(dy) < 7 or width - abs(dx) < 7:
            continue
        top, left = max(-dy, 0), max(-dx, 0)
        bottom, right = min(height, height-dy), min(width, width-dx)
        diff = cv2.absdiff(previous[top:bottom, left:right],
                           current[top+dy:bottom+dy, left+dx:right+dx])
        cost = cv2.blur(diff, (7, 7))[3:-3, 3:-3]
        # Both endpoints use the identical full patch cost. Reverse indices
        # encode the same displacement, pointing from previous to current.
        for side, (y, x) in enumerate(((0, 0), (dy, dx))):
            region = np.s_[top+3+y:bottom-3+y, left+3+x:right-3+x]
            scores = best[side][region]
            wins = cost < scores
            index[side][region][wins] = i
            np.minimum(scores, cost, out=scores)
        if i == 0:
            still = best[0].copy()
    valid = [np.isfinite(still) & (v <= .5 * still) & (v + .5 <= still) for v in best]
    y, x = np.nonzero(valid[0])
    offsets = np.asarray(OFFSETS, dtype=np.int32)
    forward = offsets[index[0][y, x]]
    ty, tx = y + forward[:, 0], x + forward[:, 1]
    residual = forward - offsets[index[1][ty, tx]]
    ok = valid[1][ty, tx] & ((residual**2).sum(axis=1) <= 1)
    y, x = y[ok], x[ok]
    quality[y, x] = 1 - best[0][y, x] / still[y, x]
    return quality


def evidence(codes):
    y = (codes.astype(np.int32) @ np.array([2126, 7152, 722], np.int32)).astype(np.float32)
    y /= 2570000
    return np.stack([match(p, q) for p, q in zip(y, y[1:])])


def restore(delta, base, local, bright, linked, quality, mode):
    if mode not in CANDIDATES:
        raise ValueError(mode)
    eligible = linked & bright
    keep = (eligible & (abs(delta) > .10) & (abs(base) < abs(delta))
            & (local * np.sign(delta) >= .5) & (quality > 0))
    if mode == "sparse":
        limit = int(eligible.sum()) // 100
        ids = np.flatnonzero(keep)
        if len(ids) > limit:
            scores = abs(delta.ravel()[ids]) * quality.ravel()[ids]
            drop = np.argsort(-scores, kind="stable")[limit:]
            keep.flat[ids[drop]] = False
    return np.where(keep, delta, base)


def render(light, codes, mode, cuts=(0,)):
    if mode == "shot":
        return h50_shot.render(light, codes, mode, cuts)
    if mode not in CANDIDATES or any(i < 0 or i >= len(light) for i in cuts):
        raise ValueError("Invalid mode or cut")
    edges = sorted(set(cuts) | {0, len(light)})

    def shot(i, j):
        def guard(delta, step, local, mean, bright, take, linked, variant):
            base = h50_shot.guard(delta, step, local, mean, bright, take, linked, "shot")
            if not np.any(linked & bright & (abs(delta) > .10) & (abs(base) < abs(delta))):
                return base
            quality = evidence(codes[i:j])[:, take]
            return restore(delta, base, local, bright, linked, quality, variant)

        return h43_assist.render(light[i:j], codes[i:j], mode, guard=guard)

    return np.concatenate([shot(i, j) for i, j in zip(edges, edges[1:])])


if __name__ == "__main__":
    cache(Path(sys.argv[1]).resolve(), REG)
