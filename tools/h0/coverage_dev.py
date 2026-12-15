"""Account for unchanged H2 highlight pixels without refitting or scoring a candidate."""
import argparse
import json
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

from tools.h0.dev_screen import DEFAULT, ROOT, decode, digest, dump
from tools.h0.family_dev import REG, W, correct

PLAN = ROOT / "configs/experiments/h2_coverage_1_5.json"


def partition(p, c, t, knots):
    code = c.max(-1)
    y = t @ W
    mask = (code < 250) & (y >= 203) & (y <= 1000)
    counts = Counter(support=int(mask.sum()))
    if len(knots) < 2:
        counts["fallback"] = counts["support"]
        return counts
    active = np.any(correct(p, c, knots) != p, axis=-1)
    counts["active"] = int((active & mask).sum())
    off = mask & ~active
    low = code <= 165
    saturated = np.ptp(p, axis=-1) / np.maximum(p.max(-1), 1e-9) >= .45
    for key, category in (("both", low & saturated), ("code", low & ~saturated),
                          ("spread", ~low & saturated), ("other", ~low & ~saturated)):
        counts[key] = int((off & category).sum())
    return counts


def run(root, path):
    if digest(path) != json.loads(PLAN.read_text())["family_sha256"]:
        raise ValueError("Unexpected H2 report")
    if digest(root / "measurements.json") != json.loads(REG.read_text())["measurements_sha256"]:
        raise ValueError("Unexpected development renders")
    report = json.loads(path.read_text())
    data = json.loads((root / "measurements.json").read_text())
    names = [k for k, r in report["rows"].items() if r["eligible"]]
    if len(names) != 85:
        raise ValueError("Wrong eligible population")

    def one(name):
        d = root / name
        movie = d / f"canonical_{DEFAULT}.mkv"
        if digest(movie) != data[name]["results"][DEFAULT]["output_sha256"]:
            raise ValueError(name)
        t, c = np.load(d / "truth.npy"), np.load(d / "canonical.npy")
        knots = {int(k): v for k, v in report["knots"][name].items()}
        counts = partition(decode(movie, t.shape), c, t, knots)
        if any(counts[k] != report["rows"][name][k] for k in ("support", "active")):
            raise ValueError("H2 count mismatch in " + name)
        if sum(counts.values()) != 2 * counts["support"]:
            raise ValueError("Incomplete partition")
        return counts

    with ThreadPoolExecutor(max_workers=3) as pool:
        rows = dict(zip(names, pool.map(one, names)))
    real = [v for k, v in rows.items() if k.endswith("_real_trim")]
    total = sum(real, Counter())

    def majority(row, key):
        return 2 * row[key] > row["support"] - row["active"]

    wins = {k: sum(majority(v, k) for v in real) for k in ("code", "spread")}
    dominant = next((k for k, n in wins.items() if majority(total, k) and 2*n > len(real)), None)
    return dict(registration=digest(PLAN), real=total, shots=len(real), wins=wins, dominant=dominant, rows=rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for key in ("root", "report", "out"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    dump(args.out, run(args.root, args.report))
