"""Post-hoc attribution of signed-step error to suppressed and retained changes."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import sys

import numpy as np

from tools.h0.h49_edges import changes
from tools.h0.h50_report import a, load, model


def buckets(ref, x, y):
    suppressed = (abs(x) > .10) & (abs(y) <= .10)
    moving = abs(ref) > .10
    result = {}
    for kind, group in (("moving", moving), ("stable", ~moving)):
        for name, mask in (("suppressed", suppressed), ("other", ~suppressed)):
            take = group & mask
            before, after = abs(x[take] - ref[take]), abs(y[take] - ref[take])
            result[kind + "_" + name] = dict(pairs=int(take.sum()), before=float(before.sum()),
                after=float(after.sum()), better=int((after < before).sum()),
                worse=int((after > before).sum()))
    return result


def inspect(root, row):
    arrays = load(root / row["clip"] / "inputs", row["hashes"])
    output = model.render(*arrays[:2], "shot")
    ref, _, steps = changes(arrays, {"shot": output})
    groups = buckets(ref, steps["shipped"], steps["shot"])
    for kind in ("moving", "stable"):
        for arm, field in (("shipped", "before"), ("shot", "after")):
            expected = row["fidelity"][arm][kind]
            parts = [groups[kind + suffix] for suffix in ("_suppressed", "_other")]
            if (sum(p["pairs"] for p in parts) != expected["pairs"] or
                    abs(sum(p[field] for p in parts) - expected["absolute"]) > 1e-8):
                raise ValueError("Attribution drift")
    return dict(clip=row["clip"], look=row["look"], groups=groups)


def main(dest, *roots):
    a.cv2.setNumThreads(1)
    result = {}
    for panel, root in zip(("h18", "h49", "fresh"), roots, strict=True):
        folder = dest / panel
        saved = json.loads((folder / "result.json").read_bytes())
        data = folder / "rows.jsonl"
        if (saved["rows"] != a.screen.digest(data) or saved["manifest"] != a.screen.digest(root / "manifest.json")
                or saved["registration"] != a.screen.digest(model.REG)):
            raise ValueError("Panel drift")
        rows = [r for r in map(json.loads, data.read_bytes().splitlines()) if "fidelity" in r]
        with ThreadPoolExecutor(3) as pool:
            views = list(pool.map(lambda row: inspect(root, row), rows))
        result[panel] = dict(rows=saved["rows"], views=views)
        print(panel, len(views), flush=True)
    a.screen.dump(dest / "attribution.json", result)


if __name__ == "__main__":
    main(*map(Path, sys.argv[1:]))
