"""H53 offline quiet-shot limit. Keep the H52 restoration rule fixed."""
from pathlib import Path
import sys
import numpy as np

from tools.h0 import h52_adaptive as prior
from tools.h0.h49_cache import cache

REG = prior.REG.with_name("h53_quiet_1_5.json")
CANDIDATES = ("quiet",)
ARMS = ("shot", "adaptive", "quiet")


def quiet(delta, local, bright, linked):
    samples = abs(delta[bright & linked & (abs(local) <= 1)])
    return len(samples) >= 1000 and np.quantile(samples, .90) <= 1/32


def guard(delta, step, local, mean, bright, take, linked, mode):
    limit = quiet(delta, local, bright, linked)

    def bounded(target):
        if not limit:
            return target
        return np.copysign(np.minimum(abs(target), abs(delta) + .005), target)

    base = prior.h50_shot.guard(delta, bounded(step), local, mean, bright, take, linked, mode)
    return bounded(base)


def render(light, codes, mode, cuts=(0,)):
    if mode == "quiet":
        return prior.render(light, codes, "adaptive", cuts, step_guard=guard)
    return prior.render(light, codes, mode, cuts)


if __name__ == "__main__":
    if len(sys.argv) == 2:
        cache(Path(sys.argv[1]).resolve(), REG)
    else:
        prior.h50_report.run(Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3]),
                             experiment=sys.modules[__name__], control="adaptive")
