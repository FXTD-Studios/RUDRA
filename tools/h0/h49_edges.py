"""H49 offline diagnostic. Only the scorers receive the HDR reference."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0 import h34_stabilize as trial, h48_persistence as model
from tools.h0.h18_cache import load
from tools.h0.h49_cache import REG, a, jobs

ARMS = ("ratio", "near")


def edge_mask(codes):
    # Integer Rec.709 weights preserve equality at the four-code boundary.
    y = codes.astype(np.int32) @ np.array([2126, 7152, 722], np.int32)
    edges = np.empty(y.shape, bool)
    for i, frame in enumerate(y):
        spread = a.cv2.morphologyEx(frame.astype(float), a.cv2.MORPH_GRADIENT,
                                    np.ones((3, 3), np.uint8), borderType=a.cv2.BORDER_REPLICATE)
        edges[i] = spread >= 4 * 257 * 10000
    return edges[1:] | edges[:-1]


def partition(ref, edge, steps, limit):
    moving = abs(ref) > .10
    x, y = steps["ratio"], steps["near"]
    changed = abs(y - x) > 1e-6
    above = abs(x) > limit
    now = abs(y) > limit

    def describe(mask):
        result = dict(pairs=int(mask.sum()), up=int((mask & ~above & now).sum()),
                      down=int((mask & above & ~now).sum()))
        for arm, d in steps.items():
            error = abs(d[mask] - ref[mask])
            result[arm + "_absolute"] = float(error.sum())
            result[arm + "_large"] = int((error > .10).sum())
            result[arm + "_agree"] = int((d[mask] * ref[mask] > 0).sum())
        return result

    result = {}
    for kind, group in (("moving", moving), ("stable", ~moving)):
        for name, region in (("edge", edge), ("flat", ~edge)):
            mask = group & region
            result[kind + "_" + name] = describe(mask)
            result[kind + "_" + name + "_changed"] = describe(mask & changed)
    return result


def changes(arrays, outputs):
    light, codes, frames, truth = arrays
    cfg = a.h.load_config(None)
    mask = (frames[1:].max(-1) >= cfg["band_lower_codes"]["clipped"]) & (
        abs(np.diff(frames.astype(np.int16), axis=0)).max(-1) <= cfg["still_codes_clipped"])

    def steps(images):
        y = np.stack([trial.h22.QA._luminance_2020(x, "rec2020") for x in images])
        cur, prev = y[1:][mask], y[:-1][mask]
        if not (np.all(cur > 0) and np.all(prev > 0) and np.isfinite(y).all()):
            raise ValueError("Invalid luminance")
        return np.log2(cur).astype(float) - np.log2(prev).astype(float)

    deltas = {k: steps(v) for k, v in dict(shipped=light, **outputs).items()}
    return steps(truth), edge_mask(codes)[mask], deltas


def trace(arrays, outputs, limit, fidelity):
    groups = partition(*changes(arrays, outputs), limit)
    for arm, metrics in fidelity.items():
        for kind, expected in metrics.items():
            for field in ("pairs", "absolute", "large"):
                key = field if field == "pairs" else arm + "_" + field
                value = sum(groups[kind + suffix][key] for suffix in ("_edge", "_flat"))
                if abs(value - expected[field]) > 1e-8:
                    raise ValueError("H34 attribution mismatch")
    return groups


def evaluate(root, row):
    if row["n"] < 50:
        return row
    arrays = load(root / row["clip"] / "inputs", row["hashes"])
    if int(a.primary(arrays[2][4], arrays[3][4]).sum()) != row["n"]:
        raise ValueError("Primary support changed")
    outputs = {k: model.render(*arrays[:2], k) for k in ARMS}
    scores = a.measure(*arrays, arms=ARMS, candidates=outputs)
    result = dict(row, **scores)
    clipped = scores["shipped"]["bands"]["clipped"]
    if clipped["result"] != "NOT_MEASURED":
        fidelity = trial.fidelity(arrays, outputs)
        for k, stats in fidelity.items():
            if sum(v["pairs"] for v in stats.values()) != scores[k]["bands"]["clipped"]["pairs"]:
                raise ValueError("Clipped support mismatch")
        result["groups"] = trace(arrays, outputs, clipped["p95"] + .01, fidelity)
    return result


def summarize(rows):
    eligible = [r for r in rows if r["n"] >= 50]
    measured = [r for r in eligible if "groups" in r]
    result = dict(listed=len(rows), eligible=len(eligible), measured=len(measured),
                  checks={}, groups={}, absolute_fail={}, relative_fail={})
    if eligible:
        result["checks"] = {k: a.h9_report.check(eligible, k) for k in ARMS}
    if measured:
        for key, fields in measured[0]["groups"].items():
            result["groups"][key] = {f: sum(r["groups"][key][f] for r in measured)
                                      for f in fields}
    for k in ("shipped", *ARMS):
        result["absolute_fail"][k] = [r["clip"] for r in measured
                                       if r[k]["bands"]["clipped"]["result"] != "PASS"]
        result["relative_fail"][k] = [r["clip"] for r in measured if r[k]["bands"]["clipped"]["p95"]
                                       > r["shipped"]["bands"]["clipped"]["p95"] + .01 + 1e-12]
    return result


def validate(rows, scenes):
    expected = [(f"{i:02d}_{look}", scene, look) for i, scene in enumerate(scenes) for look in a.LOOKS]
    if [(r["clip"], r["scene"], r["look"]) for r in rows] != expected:
        raise ValueError("Incomplete or reordered views")
    if any((r["n"] >= 50) != ("hashes" in r) for r in rows):
        raise ValueError("Support mismatch")


def main(root, dest):
    a.cv2.setNumThreads(1)
    manifest = root / "manifest.json"
    meta = json.loads(manifest.read_bytes())
    sources = root / "sources.json"
    if meta["registration"] != a.screen.digest(REG) or meta["sources"] != a.screen.digest(sources):
        raise ValueError("Registration or source drift")
    scenes = [scene for scene, path in jobs()]
    if list(json.loads(sources.read_bytes())) != scenes:
        raise ValueError("Unexpected source list")
    validate(meta["rows"], scenes)
    dest.mkdir()
    data = dest / "rows.jsonl"
    rows = []
    with data.open("x") as f, ThreadPoolExecutor(3) as pool:
        for row in pool.map(lambda r: evaluate(root, r), meta["rows"]):
            print(json.dumps(row, allow_nan=False), file=f, flush=True)
            rows.append(row)
            print(row["clip"], flush=True)
    by_look = {look: summarize([r for r in rows if r["look"] == look]) for look in a.LOOKS}
    a.screen.dump(dest / "result.json", dict(registration=meta["registration"],
                  sources=json.loads(sources.read_bytes()), manifest=a.screen.digest(manifest),
                  rows=a.screen.digest(data), looks=by_look))


if __name__ == "__main__":
    import sys
    main(*map(Path, sys.argv[1:]))
