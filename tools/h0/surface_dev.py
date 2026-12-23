"""Constrained two-dimensional highlight gain fitted on other development titles only."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np
from scipy.optimize import LinearConstraint, minimize

from tools.h0.ictcp_dev import DEFAULT, ROOT, W, correct, decode, digest, dump, results
from tools.h0.luma_dev import finish, measure

REG = ROOT / "configs/experiments/h6_surface_dev_1_5.json"
CODES = np.array([165., 185., 205., 225., 245., 255.])
LIGHT = np.arange(3., 11.)
SHAPE = (len(CODES)-1, len(LIGHT))
DIM = int(np.prod(SHAPE))


def weights(x, knots):
    i = np.clip(np.searchsorted(knots, x, side="right"), 1, len(knots)-1)
    f = np.clip((x - knots[i-1]) / (knots[i] - knots[i-1]), 0., 1.)
    return i-1, f


def coordinates(p, c):
    i, u = weights(c.max(-1), CODES)
    j, v = weights(np.log2(np.maximum(p @ W, 1e-9)), LIGHT)
    return ((i, j, (1-u)*(1-v)), (i, j+1, (1-u)*v),
            (i+1, j, u*(1-v)), (i+1, j+1, u*v))


def gain(p, c, model):
    table = np.vstack((np.zeros(len(LIGHT)), model))
    return sum(table[i, j]*w for i, j, w in coordinates(p, c))


def normal_matrix(p, t, c):
    y, truth = p @ W, t @ W
    code = c.max(-1)
    ok = (y > 0) & (truth > 0) & (code < 250)
    active = code > 165
    # Last column carries the target, so each Gram matrix contains X'X and X'b.
    design = np.zeros((*code.shape, DIM+1))
    for i, j, w in coordinates(p, c):
        r, s = np.nonzero(i > 0)
        design[r, s, (i[r, s]-1)*len(LIGHT) + j[r, s]] = w[r, s]
    design[..., -1] = np.clip(np.log2(np.divide(truth, y, out=np.ones_like(y), where=ok)), -2., 2.)
    samples = design[ok & active]
    gram = samples.T @ samples / max(256, len(samples))
    n = 0
    edges = np.zeros_like(gram)
    for axis in (0, 1):
        valid, use, x = (np.swapaxes(a, 0, axis) for a in (ok, active, design))
        mask = valid[1:] & valid[:-1] & (use[1:] | use[:-1])
        d = x[1:][mask] - x[:-1][mask]
        edges += d.T @ d
        n += len(d)
    return gram + 16 * edges / max(256, n)


def train(grams, titles, held, family):
    keys = [k for k in grams if k.split("_", 1)[1] == family and titles[int(k[:2])] != held]
    if not keys:
        return [], []
    gram = np.mean([grams[k] for k in keys], axis=0)
    a, b = gram[:-1, :-1] + .001*np.eye(DIM), gram[:-1, -1]
    basis = np.eye(DIM).reshape(*SHAPE, DIM)
    constraints = [LinearConstraint(np.diff(basis, axis=0).reshape(-1, DIM), 0., np.inf),
                   LinearConstraint(np.diff(basis, axis=1).reshape(-1, DIM), -.6, .6)]
    solution = minimize(lambda x: (x @ a @ x - 2*b @ x, 2*(a @ x-b)), np.zeros(DIM),
                        jac=True, method="SLSQP", bounds=[(0., 2.)]*DIM, constraints=constraints,
                        options=dict(ftol=1e-10, maxiter=500))
    if not solution.success:
        raise ValueError(solution.message)
    grid = solution.x.reshape(SHAPE)
    if (not np.isfinite(grid).all() or grid.min() < -1e-9 or grid.max() > 2+1e-9 or
            np.diff(grid, axis=0).min() < -1e-9 or np.abs(np.diff(grid, axis=1)).max() > .6+1e-9):
        raise ValueError("Invalid fit")
    return grid, keys


def check_ramp(model):
    y = np.geomspace(5., 950., 512)
    p = np.repeat(y[:, None], 3, axis=1)
    c = np.full_like(p, 240, dtype=np.uint8)
    slope = np.diff(gain(p, c, model)) / np.diff(np.log2(y))
    if np.abs(slope).max() > .6 + 1e-9:
        raise ValueError("Slope violation")
    for codes in [c, np.rint(np.clip(p/203, 0., 1.)**(1/2.4)*255).astype(np.uint8)]:
        out, _ = correct(p, codes, model, gain_model=gain, iterations=24)
        if (np.diff(out @ W) < 0).any():
            raise ValueError("Ramp reversal")


def run(root):
    plan = json.loads(REG.read_text())
    for stem in ("inputs", "measurements"):
        if digest(root / (stem + ".json")) != plan[stem + "_sha256"]:
            raise ValueError("Unregistered inputs")
    titles = [x["asset"].split("_")[1] for x in json.loads((root / "inputs.json").read_text())["inputs"]]
    data = json.loads((root / "measurements.json").read_text())
    if len(data) != 96 or len(titles) != 24 or len(set(titles)) != 3:
        raise ValueError("Incomplete population")

    def load(k):
        d = root / k
        movie = d / f"canonical_{DEFAULT}.mkv"
        a = data[k]["results"][DEFAULT]
        if digest(movie) != a["output_sha256"] or digest(d / "canonical.mkv") != a["source_sha256"]:
            raise ValueError(k)
        t, c = np.load(d / "truth.npy"), np.load(d / "canonical.npy")
        return decode(movie, t.shape), t, c

    with ThreadPoolExecutor(max_workers=3) as pool:
        frames = dict(zip(data, pool.map(load, data)))
        grams = {k: normal_matrix(*frame) for k, frame in frames.items()}
        folds = {k: (titles[int(k[:2])], k.split("_", 1)[1]) for k in data}
        models, manifest = {}, {}
        for held, family in sorted(set(folds.values())):
            grid, keys = train(grams, titles, held, family)
            if not keys or any(held == folds[k][0] or family != folds[k][1] for k in keys):
                raise ValueError("Invalid training fold")
            check_ramp(grid)
            models[held, family] = grid
            manifest[held + "/" + family] = dict(train=keys, grid=grid.tolist())
        if len(models) != 12:
            raise ValueError("Missing fits")

        def score(k):
            return measure(k, *frames[k], data[k]["results"], models[folds[k]], gain_model=gain)

        rows = dict(zip(data, pool.map(score, data)))
    report = finish(results(rows))
    finalize_surface_checks(report)
    return dict(registration=digest(REG), **report, fits=manifest)


def finalize_surface_checks(report):
    report["checks"].update(trim_count=report["worse_contrast"] <= 9,
                            reversals=report["tail_totals"]["reversal"] < 876,
                            family_gain=all(x["stops"] > 0 for x in report["families"].values()))
    report["verdict"] = "PASS" if all(report["checks"].values()) else "FAIL"


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    dump(args.out, run(args.root))
