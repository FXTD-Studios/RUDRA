"""Distinguish inherited and newly inverted log-luminance edges on H6's fixed tail."""
import argparse
from collections import Counter
import json
from pathlib import Path

import numpy as np

from tools.h0.ictcp_dev import W, ROOT, DEFAULT, correct, decode, digest, dump, move
from tools.h0.surface_dev import REG as H6, gain

REG = ROOT / "configs/experiments/h6_reversals_1_5.json"
NAMES = ("continuous", "requested", "projected", "encoded")


def classify(ref, stages):
    errors = abs(stages[-1] - ref)
    limit = float(np.quantile(errors, .95))
    tail = errors >= limit
    reverse = stages * ref < 0
    final = tail & reverse[-1]
    # The last non-reversed state determines which subsequent step introduced the reversal.
    index = np.where(~reverse[:-1], np.arange(1, 4)[:, None], 0).max(axis=0)
    counts = Counter({k: int((final & (index == i)).sum()) for i, k in enumerate(NAMES)})
    counts.update(tail=int(tail.sum()), reversal=int(final.sum()), baseline=int((final & reverse[0]).sum()),
                  small=int((final & (abs(ref) < .01)).sum()), resolved=int((tail & reverse[0] & ~final).sum()))
    return counts, limit


def inspect(p, t, c, grid):
    y = t @ W
    keep = (y >= 203) & (y <= 1000) & (c.max(-1) < 250)
    masks = [keep[:-1] & keep[1:], keep[:, :-1] & keep[:, 1:]]

    def diff(a):
        return np.concatenate([np.diff(a, axis=i)[m] for i, m in enumerate(masks)])

    def log(a):
        return np.log2(np.maximum(a @ W, 1e-6))

    g = gain(p, c, grid)
    g[(p.max(-1) > 1000) | (p.max(-1) <= 0)] = 0.
    use = g != 0
    projected = p.copy()
    projected[use] = move(p[use], g[use], iterations=24)
    q, _ = correct(p, c, grid, gain_model=gain, iterations=24)
    return classify(diff(log(t)), np.stack([diff(a) for a in (log(p), log(p)+g, log(projected), log(q))]))


def audit(root, path):
    if digest(path) != json.loads(REG.read_text())["surface_sha256"]:
        raise ValueError("Unexpected H6 report")
    plan = json.loads(H6.read_text())
    for stem in ("inputs", "measurements"):
        if digest(root / (stem + ".json")) != plan[stem + "_sha256"]:
            raise ValueError("Unexpected H0 population")
    titles = [x["asset"].split("_")[1] for x in json.loads((root / "inputs.json").read_text())["inputs"]]
    data = json.loads((root / "measurements.json").read_text())
    h6 = json.loads(path.read_text())
    rows = {}
    for name, r in h6["rows"].items():
        if not (r["trim"] and r["eligible"]):
            continue
        title = titles[int(name[:2])]
        fit = h6["fits"][title + "/real_trim"]
        if any(titles[int(k[:2])] == title for k in fit["train"]):
            raise ValueError("Held-out title was used for fitting")
        d = root / name
        movie = d / f"canonical_{DEFAULT}.mkv"
        a = data[name]["results"][DEFAULT]
        if digest(movie) != a["output_sha256"] or digest(d / "canonical.mkv") != a["source_sha256"]:
            raise ValueError(name)
        t, c = np.load(d / "truth.npy"), np.load(d / "canonical.npy")
        counts, p95 = inspect(decode(movie, t.shape), t, c, np.array(fit["grid"]))
        if abs(p95 - r["edge"]["p95"]) > 1e-12 or counts["reversal"] != r["edge"]["counts"]["reversal"]:
            raise ValueError(name)
        rows[name] = counts
    total = Counter()
    for row in rows.values():
        total.update(row)
    if (len(rows) != 17 or total["tail"] != 9174 or total["reversal"] != 1429 or
            sum(total[k] for k in NAMES) != total["reversal"]):
        raise ValueError("Incomplete attribution")
    return dict(registration=digest(REG), total=total, rows=rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for key in ("root", "report", "out"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    dump(args.out, audit(args.root, args.report))
