"""H5 known-family slope-limited shoulder on development frames only."""
import argparse
from pathlib import Path

import numpy as np

from tools.h0.edge_audit import edges
from tools.h0.ictcp_dev import ROOT, W, compare, correct, dump, run
from tools.h0.spatial_dev import apply_safety_checks

REG = ROOT / "configs/experiments/h5b_projection_dev_1_5.json"


def knee(y, c):
    code = c.max(-1)
    use = (code >= 145) & (code <= 185) & (y > 0)
    if use.sum() < 50:
        return 203 * (165 / 255)**2.4
    relative = (c[use].astype(float) / 165)**2.4 @ np.array([.2126, .7152, .0722])
    return float(np.median(y[use] / relative))


def gain(p, c, knots):
    y = p @ W
    upper = [v for k, v in knots.items() if k >= 210]
    if len(upper) < 2:
        return np.zeros_like(y)
    target = float(np.clip(np.median(upper), -2., 2.))
    distance = np.log2(np.maximum(y, 1e-9) / knee(y, c))
    cap = .04 * (c.max(-1).astype(float) - 165)
    return np.sign(target) * np.clip(np.minimum(.6 * distance, cap), 0., abs(target))


def measure(name, p, t, c, rows, knots, **options):
    options["iterations"] = 24
    row = compare(name, p, t, c, rows, knots, **options)
    if row["trim"] and row["eligible"]:
        q, _ = correct(p, c, knots, **options)
        row["edge"] = edges(p, t, c, {"candidate": q})["candidate"]
    return row


def screen(root, family, *, registration=REG, gain_model=gain):
    report = run(root, family, registration=registration, gain_model=gain_model, measure=measure)
    return finish(report)


def finish(report):
    trims = [r for r in report["rows"].values() if "edge" in r]
    report["worse_contrast"] = sum(r["contrast"] > 0 for r in trims)
    report["checks"]["fewer_worse"] = report["worse_contrast"] < 14
    report["tail_totals"] = {k: sum(r["edge"]["counts"][k] for r in trims)
                             for k in ("tail", "excess", "reversal")}
    apply_safety_checks(report)
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for key in ("root", "family", "out"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    dump(args.out, screen(args.root, args.family))
