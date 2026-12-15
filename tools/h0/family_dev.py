"""Cross-fit a known-look luminance correction on registered development frames."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0.dev_screen import DEFAULT, ROOT, decode, digest, dump
from tools.h0.highlight_only import W, evaluate, summary

REG = ROOT / "configs/experiments/h2_family_dev_1_5.json"


def sample(p, t, c):
    x = c.max(-1).astype(float)
    y, target = p @ W, t @ W
    valid = (x < 250) & (y > 0) & (target > 0)
    knots = {}
    for k in range(170, 251, 10):
        use = valid & (np.abs(x - k) <= 10)
        if use.sum() >= 50:
            knots[k] = float(np.median(np.log2(target[use] / y[use])))
    return knots


def fit(samples, titles, name):
    shot, family = name.split("_", 1)
    train = [s for key, s in samples.items()
             for i, look in [key.split("_", 1)]
             if family == look and titles[int(i)] != titles[int(shot)]]
    knots = {}
    for k in range(170, 251, 10):
        values = [s[k] for s in train if k in s]
        if len(values) >= 3:
            knots[k] = float(np.median(values))
    return knots


def smooth(x):
    u = np.clip(x, 0., 1.)
    return u*u*(3 - 2*u)


def correct(p, c, knots):
    if len(knots) < 2:
        return p
    x = c.max(-1).astype(float)
    peak = np.maximum(p.max(-1), 1e-9)
    spread = np.ptp(p, axis=-1) / peak
    gain = np.interp(x, sorted(knots), [knots[k] for k in sorted(knots)])
    stops = np.clip(gain, -2., 2.) * smooth((x - 165)/40) * (1 - smooth((spread - .15)/.30))
    return p * np.minimum(np.exp2(stops), np.maximum(1., 1000./peak))[..., None]


def run(root):
    reg = json.loads(REG.read_text())
    for key in ("inputs", "measurements"):
        if digest(root / (key + ".json")) != reg[key + "_sha256"]:
            raise ValueError("Unregistered development set")
    data = json.loads((root / "measurements.json").read_text())
    titles = [r["asset"].split("_")[1] for r in json.loads((root / "inputs.json").read_text())["inputs"]]

    def load(name):
        d = root / name
        t, c = np.load(d / "truth.npy"), np.load(d / "canonical.npy")
        movie = d / f"canonical_{DEFAULT}.mkv"
        row = data[name]["results"][DEFAULT]
        if digest(movie) != row["output_sha256"] or digest(d / "canonical.mkv") != row["source_sha256"]:
            raise ValueError("Render or source mismatch")
        return decode(movie, t.shape), t, c

    with ThreadPoolExecutor(max_workers=3) as pool:
        frames = dict(zip(data, pool.map(load, data)))
        samples = {k: sample(*v) for k, v in frames.items()}
        models = {k: fit(samples, titles, k) for k in data}

        def measure(k):
            p, t, c = frames[k]
            q = correct(p, c, models[k])
            choice = DEFAULT if np.array_equal(p, q) else "family"
            return evaluate(k, choice, data[k]["results"], p, q, t, c)

        rows = dict(zip(data, pool.map(measure, data)))
    result = summary(list(rows.values()))
    switched = [k for k, r in rows.items() if r["choice"] != DEFAULT]
    losses = [k for k in switched if rows[k]["pu"][1] < -1]
    result["checks"].update(all_loss=len(losses) < .02 * len(switched),
                            paired_colour=result["paired_real_colour"] == 22)
    result["verdict"] = "PASS" if all(result["checks"].values()) else "FAIL"
    return dict(result, registration=digest(REG), all_switched=len(switched), losses=losses,
                knots=models, rows=rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    dump(args.out, run(args.root))
