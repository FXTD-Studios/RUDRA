"""Account for local contrast errors on the H3 / H4 development trims."""
import argparse
from collections import Counter
import json
from pathlib import Path

import numpy as np

from tools.h0.ictcp_dev import ROOT, H2, REG as H3, DEFAULT, W, correct, decode, digest, dump
from tools.h0.spatial_dev import spatial

REG = ROOT / "configs/experiments/h5_edge_audit_1_5.json"


def edges(p, t, c, variants):
    code = c.max(-1)
    y = t @ W
    primary = (y >= 203) & (y <= 1000) & (code < 250)
    pairs = [(primary[:-1] & primary[1:]), (primary[:, :-1] & primary[:, 1:])]

    def diff(a):
        return np.concatenate([np.diff(a, axis=i)[mask] for i, mask in enumerate(pairs)])

    low = np.concatenate([np.minimum(code[:-1], code[1:])[pairs[0]],
                          np.minimum(code[:, :-1], code[:, 1:])[pairs[1]]])
    vertical = np.arange(len(low)) < pairs[0].sum()
    ref = diff(np.log2(y.clip(min=1e-6)))
    base = diff(np.log2((p @ W).clip(min=1e-6)))
    rows = {}
    h3_tail = None
    for name, q in variants.items():
        step = diff(np.log2((q @ W).clip(min=1e-6)))
        err = np.abs(step - ref)
        p95 = float(np.quantile(err, .95))
        tail = err >= p95
        high = np.abs(step) > np.abs(ref)
        reversal = (step * ref) < 0
        slope = np.abs(step - base) > .01
        if name == "h3":
            h3_tail = tail
        counts = dict(tail=int(tail.sum()))
        for key, mask in dict(vertical=vertical, horizontal=~vertical, low=low <= 165,
                              knee=(low > 165) & (low < 205), shoulder=low >= 205,
                              steep=slope, flat=~slope, excess=high, reversal=reversal).items():
            counts[key] = int((mask & tail).sum())
        if name == "h4":
            counts["also_h3"] = int((tail & h3_tail).sum())
        for keys in [("vertical", "horizontal"), ("low", "knee", "shoulder"), ("steep", "flat")]:
            if sum(counts[k] for k in keys) != counts["tail"]:
                raise ValueError("Edge partition mismatch")
        rows[name] = dict(counts=counts, p95=p95,
                          signed=float(np.mean(((step - ref) * np.sign(ref))[tail])),
                          magnitude=float(np.mean((np.abs(step) - np.abs(ref))[tail])))
    return rows


def run(root, reports):
    reg = json.loads(REG.read_text())
    paths = {"h3": reports / "ictcp.json", "h4": reports / "spatial.json"}
    for key, path in paths.items():
        if digest(path) != reg[key]:
            raise ValueError(key)
    if (digest(reports / "family.json") != json.loads(H3.read_text())["family_sha256"] or
            digest(root / "measurements.json") != json.loads(H2.read_text())["measurements_sha256"]):
        raise ValueError("Wrong development set")
    models = json.loads((reports / "family.json").read_text())["knots"]
    records = json.loads((root / "measurements.json").read_text())
    old = {k: json.loads(v.read_text())["rows"] for k, v in paths.items()}
    rows = {}
    for k, row in old["h3"].items():
        if not (row["eligible"] and row["trim"]):
            continue
        d = root / k
        a = records[k]["results"][DEFAULT]
        movie = d / f"canonical_{DEFAULT}.mkv"
        if digest(movie) != a["output_sha256"] or digest(d / "canonical.mkv") != a["source_sha256"]:
            raise ValueError(k)
        t, c = np.load(d / "truth.npy"), np.load(d / "canonical.npy")
        p = decode(movie, t.shape)
        knots = {int(i): v for i, v in models[k].items()}
        variants = dict(default=p, h3=correct(p, c, knots)[0], h4=correct(p, c, knots, filter_stops=spatial)[0])
        rows[k] = edges(p, t, c, variants)
        for key, entry in rows[k].items():
            change = 0 if key == "default" else old[key][k]["contrast"]
            if abs(entry["p95"] - a["contrast_error_p95_stops"] - change) > 1e-12:
                raise ValueError((key, k, "p95 mismatch"))
    if len(rows) != 17:
        raise ValueError("Incomplete population")
    summary = {}
    for key in ("default", "h3", "h4"):
        items = [r[key]["counts"] for r in rows.values()]
        total = sum(map(Counter, items), Counter())
        wins = sum(2*x["excess"] > x["tail"] for x in items)
        summary[key] = dict(total, wins=wins, dominant=wins > 8 and 2*total["excess"] > total["tail"])
    return dict(registration=digest(REG), summary=summary, rows=rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for key in ("root", "reports", "out"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    dump(args.out, run(args.root, args.reports))
