"""Score H50 without combining earlier panels and fresh development scenes."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import sys

from tools.h0 import h34_stabilize as trial, h50_shot as model
from tools.h0.h49_cache import a, jobs
from tools.h0.h49_edges import load, validate

BASE = a.screen.ROOT / "reports/h0"
ARMS = ("shipped", *model.ARMS)


def evaluate(root, row, old=None, *, experiment=model, control="near"):
    if old is not None and any(old[k] != v for k, v in row.items()):
        raise ValueError("Panel drift")
    if row["n"] < 50:
        return row
    arrays = load(root / row["clip"] / "inputs", row["hashes"])
    if int(a.primary(arrays[2][4], arrays[3][4]).sum()) != row["n"]:
        raise ValueError("Changed support")
    outputs = {k: experiment.render(*arrays[:2], k) for k in experiment.ARMS}
    scores = a.measure(*arrays, arms=experiment.ARMS, candidates=outputs)
    if old is not None and any(scores[k] != old[k] for k in ("shipped", control)):
        raise ValueError("Control drift " + row["clip"])
    result = dict(row, **scores)
    if scores["shipped"]["bands"]["clipped"]["result"] != "NOT_MEASURED":
        result["fidelity"] = trial.fidelity(arrays, outputs)
        for k, groups in result["fidelity"].items():
            if sum(v["pairs"] for v in groups.values()) != scores[k]["bands"]["clipped"]["pairs"]:
                raise ValueError("Pair count drift")
    return result


def summarize(rows, *, experiment=model):
    eligible = [r for r in rows if r["n"] >= 50]
    measured = [r for r in eligible if "fidelity" in r]
    result = dict(listed=len(rows), eligible=len(eligible), measured=len(measured),
                  motion=sum(r["shipped"]["motion_pairs"] >= 1000 for r in eligible),
                  checks={}, absolute_fail={}, relative_fail={}, errors={})
    if eligible:
        result["checks"] = {k: a.h9_report.check(eligible, k) for k in experiment.ARMS}
    for k in ("shipped", *experiment.ARMS):
        result["absolute_fail"][k] = [r["clip"] for r in measured
                                       if r[k]["bands"]["clipped"]["result"] != "PASS"]
        result["relative_fail"][k] = [r["clip"] for r in measured if r[k]["bands"]["clipped"]["p95"]
                                       > r["shipped"]["bands"]["clipped"]["p95"] + .01 + 1e-12]
        result["errors"][k] = {}
        for kind in ("moving", "stable"):
            group = [r["fidelity"][k][kind] for r in measured]
            n = sum(g["pairs"] for g in group)
            result["errors"][k][kind] = dict(pairs=n, large=sum(g["large"] for g in group),
                mae=sum(g["absolute"] for g in group) / n if n else None)
    return result


def panel(root, name, *, experiment=model):
    manifest = root / "manifest.json"
    cfg = json.loads(experiment.REG.read_bytes())
    meta = json.loads(manifest.read_bytes())
    digest = a.screen.digest(manifest)
    if name in cfg["prior"]:
        prior = BASE / name
        report = prior / "result.json"
        if a.screen.digest(report) != cfg["prior"][name]:
            raise ValueError("Changed baseline")
        saved = json.loads(report.read_bytes())
        src = prior / "rows.jsonl"
        if saved["manifest"] != digest or saved["rows"] != a.screen.digest(src):
            raise ValueError("Changed historical inputs")
        old = list(map(json.loads, src.read_bytes().splitlines()))
    elif name == "fresh":
        sources = root / "sources.json"
        if meta["registration"] != a.screen.digest(experiment.REG) or meta["sources"] != a.screen.digest(sources):
            raise ValueError("Fresh cache drift")
        scenes = [s for s, _ in jobs(experiment.REG)]
        hashes = json.loads(sources.read_bytes())
        previous = json.loads((BASE / "h49_edges/result.json").read_bytes())["sources"]
        if list(hashes) != scenes or len(set(hashes.values())) != 32 or set(hashes.values()) & set(previous.values()):
            raise ValueError("Duplicate or unexpected source")
        for key, expected in cfg["prior"].items():
            report = BASE / key / "result.json"
            if a.screen.digest(report) != expected:
                raise ValueError("Changed prior panel")
            prior_sources = json.loads(report.read_bytes()).get("sources", {})
            if set(hashes.values()) & set(prior_sources.values()):
                raise ValueError("Reused scene content")
        validate(meta["rows"], scenes)
        old = [None] * len(meta["rows"])
    else:
        raise ValueError(name)
    return digest, list(zip(meta["rows"], old, strict=True))


def run(root, name, dest, *, experiment=model, control="near"):
    a.cv2.setNumThreads(1)
    digest, records = panel(root, name, experiment=experiment)
    dest.mkdir()
    rows = []
    data = dest / "rows.jsonl"
    with data.open("x") as f, ThreadPoolExecutor(3) as pool:
        for r in pool.map(lambda args: evaluate(root, *args, experiment=experiment, control=control), records):
            print(json.dumps(r, allow_nan=False), file=f, flush=True)
            rows.append(r)
            if len(rows) % 8 == 0:
                print(name, len(rows), flush=True)
    by_look = {look: summarize([r for r in rows if r["look"] == look], experiment=experiment) for look in a.LOOKS}
    summary = dict(panel=name, registration=a.screen.digest(experiment.REG), manifest=digest,
                   rows=a.screen.digest(data), looks=by_look)
    if name == "fresh":
        summary["sources"] = json.loads((root / "sources.json").read_bytes())
    a.screen.dump(dest / "result.json", summary)


if __name__ == "__main__":
    run(Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3]))
