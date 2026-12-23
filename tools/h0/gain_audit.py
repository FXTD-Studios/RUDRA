"""Attribute H5b contrast changes to successive stages on the same final-tail edges."""
import argparse
from collections import Counter
import json
from pathlib import Path

import numpy as np

from tools.h0.ictcp_dev import H2, ROOT, W, correct, digest, dump, move
from tools.h0.luma_dev import REG as H5B, gain, knee

REG = ROOT / "configs/experiments/h6_gain_audit_1_5.json"
STAGES = ("slope", "guard", "projection", "rounding")


def attribute(primary, fields):
    pairs = [primary[:-1] & primary[1:], primary[:, :-1] & primary[:, 1:]]

    def step(a):
        return np.concatenate([np.diff(a, axis=i)[pair] for i, pair in enumerate(pairs)])

    truth, *steps = map(step, fields)
    errors = np.abs(np.stack(steps) - truth)
    p95 = float(np.quantile(errors[-1], .95))
    tail = errors[-1] >= p95
    increments = np.diff(errors[:, tail], axis=0)
    net = float((errors[-1, tail] - errors[0, tail]).mean())
    means = increments.mean(axis=1)
    if abs(net - means.sum()) > 1e-12:
        raise ValueError("Attribution did not telescope")
    return dict(p95=p95, n=int(tail.sum()), net=net, mean=dict(zip(STAGES, means.tolist())),
                positive=dict(zip(STAGES, np.maximum(increments, 0).sum(axis=1).tolist())))


def inspect(p, t, c, knots):
    y = p @ W
    code = c.max(-1)
    base = np.log2(np.maximum(y, 1e-6))
    pivot = knee(y, c)
    upper = [v for k, v in knots.items() if k >= 210]
    target = np.clip(np.median(upper), -2., 2.) if len(upper) >= 2 else 0.
    raw = np.sign(target) * np.clip(.6 * (base - np.log2(pivot)), 0., abs(target))
    requested = gain(p, c, knots)
    use = (requested != 0) & (p.max(-1) <= 1000) & (p.max(-1) > 0)
    projected = p.copy()
    projected[use] = move(p[use], requested[use], iterations=24)
    q, _ = correct(p, c, knots, gain_model=gain, iterations=24)
    ref = t @ W
    primary = (ref >= 203) & (ref <= 1000) & (code < 250)
    spread = np.ptp(p, axis=-1) / np.maximum(p.max(-1), 1e-9)
    skipped = primary & (code > 165) & (spread >= .45) & np.all(q == p, axis=-1)
    row = attribute(primary, [np.log2(np.maximum(ref, 1e-6)), base, base + raw, base + requested,
                              np.log2(np.maximum(projected @ W, 1e-6)), np.log2(np.maximum(q @ W, 1e-6))])
    row.update(skipped=int(skipped.sum()), below=int((skipped & (y <= pivot)).sum()), knee=pivot)
    return row


def audit(root, reports):
    from tools.h0.dev_screen import DEFAULT, decode
    path = reports / "luma.json"
    if (digest(path) != json.loads(REG.read_text())["h5b_sha256"] or
            digest(reports / "family.json") != json.loads(H5B.read_text())["family_sha256"] or
            digest(root / "measurements.json") != json.loads(H2.read_text())["measurements_sha256"]):
        raise ValueError("Unexpected inputs")
    old = json.loads(path.read_text())["rows"]
    models = json.loads((reports / "family.json").read_text())["knots"]
    records = json.loads((root / "measurements.json").read_text())
    rows = {}
    wins = Counter()
    for key, r in old.items():
        if not (r["trim"] and r["eligible"]):
            continue
        d = root / key
        movie = d / f"canonical_{DEFAULT}.mkv"
        expected = records[key]["results"][DEFAULT]
        if digest(movie) != expected["output_sha256"] or digest(d / "canonical.mkv") != expected["source_sha256"]:
            raise ValueError(key)
        t, c = np.load(d / "truth.npy"), np.load(d / "canonical.npy")
        knots = {int(k): v for k, v in models[key].items()}
        x = inspect(decode(movie, t.shape), t, c, knots)
        if abs(x["p95"] - r["edge"]["p95"]) > 1e-12 or x["n"] != r["edge"]["counts"]["tail"]:
            raise ValueError(key)
        if r["contrast"] > 0:
            wins[max(STAGES, key=x["positive"].get)] += 1
        rows[key] = x
    n = sum(x["n"] for x in rows.values())
    if len(rows) != 17 or n != 9174:
        raise ValueError("Incomplete audit")
    mean = {k: sum(x["mean"][k]*x["n"] for x in rows.values()) / n for k in STAGES}
    positive = {k: sum(x["positive"][k] for x in rows.values()) for k in STAGES}
    net = sum(x["net"]*x["n"] for x in rows.values()) / n
    if abs(sum(mean.values()) - net) > 1e-12:
        raise ValueError("Pooled mismatch")
    lead = next((k for k in STAGES if 2*wins[k] > sum(wins.values()) and
                 2*positive[k] > sum(positive.values())), None)
    return dict(registration=digest(REG), n=n, net=net, mean=mean, positive=positive, wins=wins, lead=lead,
                skipped=sum(x["skipped"] for x in rows.values()), below=sum(x["below"] for x in rows.values()),
                rows=rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for key in ("root", "reports", "out"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    dump(args.out, audit(args.root, args.reports))
