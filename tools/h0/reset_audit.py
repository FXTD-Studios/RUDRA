"""Distinguish H7 restoration flags from pixels actually changed and then restored."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0.order_dev import (DEFAULT, H6, REG as H7, ROOT, bounded_gain, decode, digest, dump,
                                project_stops, restore_order)

REG = ROOT / "configs/experiments/h7_reset_audit_1_5.json"


def run(root, reports):
    reg = json.loads(REG.read_text())
    h6 = json.loads(H6.read_text())
    for path, expected in [(reports / "order.json", reg["order_sha256"]),
                           (reports / "partial.json", reg["partial_sha256"]),
                           (reports / "surface.json", json.loads(H7.read_text())["surface_sha256"]),
                           (root / "measurements.json", h6["measurements_sha256"]),
                           (root / "inputs.json", h6["inputs_sha256"])]:
        if digest(path) != expected:
            raise ValueError(path)
    fits = json.loads((reports / "surface.json").read_text())["fits"]
    titles = [x["asset"].split("_")[1] for x in json.loads((root / "inputs.json").read_text())["inputs"]]
    data = json.loads((root / "measurements.json").read_text())
    old = json.loads((reports / "order.json").read_text())
    partial = json.loads((reports / "partial.json").read_text())["order"]["resets"]

    def one(name):
        d = root / name
        movie = d / f"canonical_{DEFAULT}.mkv"
        a = data[name]["results"][DEFAULT]
        if digest(movie) != a["output_sha256"] or digest(d / "canonical.mkv") != a["source_sha256"]:
            raise ValueError(name)
        c = np.load(d / "canonical.npy")
        p = decode(movie, c.shape)
        key = titles[int(name[:2])] + "/" + name.split("_", 1)[1]
        q, _ = project_stops(p, bounded_gain(p, c, np.array(fits[key]["grid"])), iterations=24)
        out, flagged, passes = restore_order(p, q)
        stored = old["rows"][name]["order"]
        if (flagged, passes) != (stored["resets"], stored["passes"]):
            raise ValueError(name)
        return int(np.count_nonzero(np.any(p != q, axis=-1) & np.all(p == out, axis=-1)))

    with ThreadPoolExecutor(max_workers=3) as pool:
        counts = dict(zip(data, pool.map(one, data)))
    actual = sum(counts.values())
    return dict(registration=digest(REG), flags=old["order"]["resets"], actual=actual,
                partial=partial, lower=partial < actual, counts=counts)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for key in ("root", "reports", "out"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    dump(args.out, run(args.root, args.reports))
