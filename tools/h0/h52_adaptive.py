"""H52 development-only adaptive restoration of tracked changes."""
from pathlib import Path
import sys

import numpy as np

from tools.h0 import h43_assist, h50_shot, h51_motion, h50_report
from tools.h0.h49_cache import cache

REG = h51_motion.REG.with_name("h52_adaptive_1_5.json")
CANDIDATES = ("adaptive",)
ARMS = ("shot", *CANDIDATES)


def budget(delta, base, support):
    n = int(support.sum())
    if n < 1000:
        return 0
    used = int(np.count_nonzero(abs(base[support]) > .097))
    strong = int(np.count_nonzero(abs(delta[support]) > .10))
    remaining = max(0, n // 50 - used)
    return remaining * max(0, 15*n - 100*strong) // (15*n)


def select(delta, base, eligible, quality, count):
    ids = np.flatnonzero(eligible & (quality >= .75))
    scores = abs(delta.ravel()[ids]) * quality.ravel()[ids]
    chosen = ids[np.argsort(-scores, kind="stable")[:count]]
    result = base.copy()
    result.flat[chosen] = delta.flat[chosen]
    return result


def render(light, codes, mode, cuts=(0,), *, step_guard=h50_shot.guard):
    if mode == "shot":
        return h50_shot.render(light, codes, mode, cuts)
    if mode != "adaptive" or any(i < 0 or i >= len(light) for i in cuts):
        raise ValueError("Invalid mode or cut")
    edges = sorted(set(cuts) | {0, len(light)})

    def shot(i, j):
        def guard(delta, step, local, mean, bright, take, linked, variant):
            base = step_guard(delta, step, local, mean, bright, take, linked, "shot")
            support = bright & linked & (abs(local) <= 2)
            count = budget(delta, base, support)
            sign = np.sign(delta)
            eligible = (bright & linked & (abs(delta) > .10) & (abs(base) < abs(delta))
                        & (local * sign >= 1) & (mean * sign >= 1))
            if not count or not eligible.any():
                return base
            quality = h51_motion.evidence(codes[i:j])[:, take]
            return select(delta, base, eligible, quality, count)

        return h43_assist.render(light[i:j], codes[i:j], mode, guard=guard)

    return np.concatenate([shot(i, j) for i, j in zip(edges, edges[1:])])


if __name__ == "__main__":
    if len(sys.argv) == 2:
        cache(Path(sys.argv[1]).resolve(), REG)
    else:
        h50_report.run(Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3]),
                       experiment=sys.modules[__name__], control="shot")
