"""Independent absolute and relative clipped checks, including the long repeat."""
import json
from pathlib import Path
import sys

from tools.h0 import h50_report as report, h51_motion as model

PANELS = {"h18": "h50_shot/h18", "h49": "h50_shot/h49",
          "h50": "h50_shot/fresh", "fresh": "fresh"}
KNOWN = {("h18", "05_aces1"), ("h49", "02_aces1"), ("h50", "09_aces1"),
         ("h50", "25_aces1"), ("h50", "25_aces2")}
ARMS = ("shipped", *model.ARMS)


def view(row, arms=ARMS):
    limit = row["shipped"]["bands"]["clipped"]["p95"] + .01
    result = {}
    for arm in arms:
        band = row[arm]["bands"]["clipped"]
        stats = row["fidelity"][arm]
        if (band["result"] == "NOT_MEASURED" or band["pairs"] != sum(g["pairs"] for g in stats.values())
                or band["pairs"] != row["shipped"]["bands"]["clipped"]["pairs"]):
            raise ValueError("Inconsistent clipped support")
        result[arm] = dict(p95=band["p95"], absolute=band["p95"] <= .10,
                           relative=band["p95"] <= limit + 1e-12,
                           moving_high=stats["moving"]["high"], stable_high=stats["stable"]["high"])
    return dict(pairs=band["pairs"], relative_limit=limit, arms=result)


def totals(views, arms=ARMS):
    return {arm: dict(absolute_fail=[key for key, v in views.items() if not v["arms"][arm]["absolute"]],
                      relative_fail=[key for key, v in views.items() if not v["arms"][arm]["relative"]],
                      **{k: sum(v["arms"][arm][k] for v in views.values())
                         for k in ("moving_high", "stable_high")}) for arm in arms}


def audit(folder, *, experiment=model, panels=PANELS):
    arms = ("shipped", *experiment.ARMS)
    digest = report.a.screen.digest
    reg = digest(experiment.REG)
    cfg = json.loads(experiment.REG.read_bytes())
    views, sources, comparisons = {}, {}, {}
    seen = set()
    for name, panel in panels.items():
        data = folder / name / "rows.jsonl"
        path = folder / name / "result.json"
        saved = json.loads(path.read_bytes())
        sources[name] = digest(path)
        if saved["panel"] != panel or saved["registration"] != reg or saved["rows"] != digest(data):
            raise ValueError("Unverified panel")
        rows = list(map(json.loads, data.read_bytes().splitlines()))
        scenes = [r["scene"] for r in rows[::2]]
        report.validate(rows, scenes)
        if len(set(scenes)) != len(scenes) or len(scenes) != (25 if name == "h18" else 32) or seen.intersection(scenes):
            raise ValueError("Scene overlap or missing scenes")
        seen.update(scenes)
        if panel in cfg["prior"]:
            prior = report.BASE / panel
            if digest(prior / "result.json") != cfg["prior"][panel]:
                raise ValueError("Historical report drift")
            for r, old in zip(rows, map(json.loads, (prior / "rows.jsonl").read_bytes().splitlines()), strict=True):
                if any(r.get(k) != old.get(k) for k in ("scene", "clip", "n", "hashes", "shipped", "shot")):
                    raise ValueError("Unmatched control")
        for look in report.a.LOOKS:
            group = [r for r in rows if r["look"] == look]
            summary = report.summarize(group, experiment=experiment)
            if summary != saved["looks"][look]:
                raise ValueError("Score drift")
            errors = summary["errors"]
            comparisons[name + "/" + look] = {
                k: {kind: {control: errors[k][kind]["mae"] <= errors[control][kind]["mae"]
                           if errors[k][kind]["pairs"] else None for control in ("shipped", "shot")}
                    for kind in ("moving", "stable")} for k in experiment.CANDIDATES}
        for row in rows:
            expected = row["n"] >= 50 and row["shipped"]["bands"]["clipped"]["result"] != "NOT_MEASURED"
            if expected != ("fidelity" in row):
                raise ValueError("Missing or unsupported fidelity")
            if expected:
                views[name + "/" + row["clip"]] = view(row, arms)
    known = sorted(name + "/" + clip for name, clip in KNOWN)
    if not set(known).issubset(views):
        raise ValueError("Regression case missing")
    path = folder / "long.json"
    sources["long"] = digest(path)
    repeat = json.loads(path.read_bytes())
    if (repeat["registration"] != reg or repeat["frames"] != 33 or
            [r["clip"] for r in repeat["rows"]] != ["19_aces1", "19_aces2"]):
        raise ValueError("Extension changed")
    long = {r["clip"]: view(r, arms) for r in repeat["rows"]}
    return dict(registration=reg, sources=sources, scenes=len(seen), known=known, views=views,
                totals=totals(views, arms), comparisons=comparisons, long=long, long_totals=totals(long, arms))


if __name__ == "__main__":
    folder = Path(sys.argv[1])
    report.a.screen.dump(folder / "audit.json", audit(folder))
