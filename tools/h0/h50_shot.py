"""H50 shot-dependent limits on H48 highlight assistance. Offline only."""
from pathlib import Path
import sys

import numpy as np

from tools.h0 import h43_assist, h45_pixel, h48_persistence
from tools.h0.h49_cache import REG as PRIOR_REG, cache

REG = PRIOR_REG.with_name("h50_shot_1_5.json")
CANDIDATES = ("shot", "bounded")
ARMS = ("lift", "near", *CANDIDATES)


def ceiling(delta, local, bright, linked):
    support = linked & bright & (abs(local) <= 2.)
    samples = abs(delta[support])
    if len(samples) < 1000:
        return 0.
    return min(.09375, float(np.quantile(samples, .90)) + .005)


def restrict(delta, proposal, cap, mode):
    if mode not in CANDIDATES:
        raise ValueError(mode)
    magnitude = abs(delta)
    allowed = np.maximum(magnitude, cap)
    if mode == "bounded":
        allowed = np.minimum(allowed, magnitude + 1/128)
    return np.copysign(np.minimum(abs(proposal), allowed), proposal)


def guard(delta, step, local, mean, bright, take, linked, mode):
    proposed = h48_persistence.guard(delta, step, local, mean, bright, take, linked, "near")
    return restrict(delta, proposed, ceiling(delta, local, bright, linked), mode)


def render(light, codes, mode, cuts=(0,)):
    if mode == "lift":
        return h45_pixel.render(light, codes, mode, cuts)
    if mode == "near":
        return h48_persistence.render(light, codes, mode, cuts)
    if mode not in CANDIDATES:
        raise ValueError(mode)
    return h43_assist.render(light, codes, mode, cuts, guard=guard)


if __name__ == "__main__":
    cache(Path(sys.argv[1]).resolve(), REG)
