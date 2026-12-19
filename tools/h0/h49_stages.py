"""Post-hoc stage attribution on every relative clipped failure from H48 and H49."""
import json
from pathlib import Path

import numpy as np

from tools.h0 import h41_temporal, h45_pixel, h49_edges as diag
from tools.h0.h49_edges import a, trial


def inspect(root, row):
    arrays = diag.load(root / row["clip"] / "inputs", row["hashes"])
    outputs = dict(adjacent=h41_temporal.render(*arrays[:2], "adjacent"),
                   lift=h45_pixel.render(*arrays[:2], "lift"),
                   ratio=diag.model.render(*arrays[:2], "ratio"),
                   near=diag.model.render(*arrays[:2], "near"))
    ref, edge, steps = diag.changes(arrays, outputs)
    limit = row["shipped"]["bands"]["clipped"]["p95"] + .01
    stable = abs(ref) <= .10
    stages = {}
    previous = abs(steps["shipped"]) > limit
    for name, delta in steps.items():
        hist = trial.h22.QA._Hist()
        hist.add(abs(delta))
        score = a.h.stats(hist, a.h.load_config(None))
        if name in row and score != row[name]["bands"]["clipped"]:
            raise ValueError("Histogram drift")
        above = abs(delta) > limit
        added = above & ~previous
        stages[name] = dict(p95=score["p95"], above=int(above.sum()), up=int(added.sum()),
                            down=int((previous & ~above).sum()), stable_up=int((added & stable).sum()),
                            stable_edge_up=int((added & stable & edge).sum()),
                            stable_flat_up=int((added & stable & ~edge).sum()))
        previous = above
    return dict(clip=row["clip"], scene=row["scene"], pairs=len(ref), limit=limit, stages=stages)


def main(old, new, dest):
    result = {}
    for folder, root in (("h48_persistence", old), ("h49_edges", new)):
        report = a.screen.ROOT / "reports/h0" / folder
        meta = json.loads((report / "result.json").read_bytes())
        data = report / "rows.jsonl"
        if meta["rows"] != a.screen.digest(data) or meta["manifest"] != a.screen.digest(root / "manifest.json"):
            raise ValueError("Baseline drift")
        views = []
        for row in map(json.loads, data.read_bytes().splitlines()):
            if row["n"] < 50:
                continue
            base = row["shipped"]["bands"]["clipped"]
            if base["result"] != "NOT_MEASURED" and any(
                    row[k]["bands"]["clipped"]["p95"] > base["p95"] + .01 + 1e-12 for k in diag.ARMS):
                views.append(inspect(root, row))
        result[folder] = dict(baseline=meta["rows"], views=views)
    a.screen.dump(dest, result)


if __name__ == "__main__":
    import sys
    main(*map(Path, sys.argv[1:]))
