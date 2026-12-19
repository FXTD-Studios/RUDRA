"""Replay the same H49 edge partition on the earlier H48 validation inputs."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

from tools.h0.h49_edges import ARMS, REG, a, load, model, trace


def replay(root, dest):
    a.cv2.setNumThreads(1)
    prior = a.screen.ROOT / "reports/h0/h48_persistence"
    saved = json.loads((prior / "result.json").read_bytes())
    data = prior / "rows.jsonl"
    if (saved["rows"] != a.screen.digest(data)
            or saved["manifest"] != a.screen.digest(root / "manifest.json")
            or saved["registration"] != a.screen.digest(model.REG)):
        raise ValueError("Historical inputs changed")
    rows = [r for r in map(json.loads, data.read_bytes().splitlines()) if r["n"] >= 50
            and r["shipped"]["bands"]["clipped"]["result"] != "NOT_MEASURED"]
    if len(rows) != 23:
        raise ValueError("Historical support changed")

    def run(row):
        arrays = load(root / row["clip"] / "inputs", row["hashes"])
        outputs = {k: model.render(*arrays[:2], k) for k in ARMS}
        limit = row["shipped"]["bands"]["clipped"]["p95"] + .01
        fidelity = {k: row["fidelity"][k] for k in ("shipped", *ARMS)}
        return dict(clip=row["clip"], look=row["look"], scene=row["scene"],
                    groups=trace(arrays, outputs, limit, fidelity))

    with ThreadPoolExecutor(2) as pool:
        views = list(pool.map(run, rows))
    a.screen.dump(dest, dict(registration=a.screen.digest(REG), baseline=saved["rows"], views=views))


if __name__ == "__main__":
    import sys
    replay(*map(Path, sys.argv[1:]))
