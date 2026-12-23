"""Apply the registered H9 gates and added H11 shot-level checks."""
import argparse
from collections import defaultdict
import json
from pathlib import Path

import numpy as np

from tools.h0.h9_report import check
from tools.h0.h10_report import pair
from tools.h0.h11_shot import ARMS, prior


def exposure(rows):
    by_scene = defaultdict(list)
    missing = []
    for r in rows:
        truth,estimate = r["recorded_ev"],r["estimated_ev"]
        if estimate is None:
            missing.append(r["clip"])
        else:
            by_scene[r["scene"]].append([abs(truth),abs(estimate-truth)])
    if not by_scene:
        return dict(missing=missing,passed=False)
    zero,blind = np.array([np.mean(v,axis=0) for _,v in sorted(by_scene.items())]).T
    difference = pair(zero-blind)
    return dict(scenes=len(zero),zero=float(zero.mean()),blind=float(blind.mean()),
                improvement=difference,missing=missing,
                passed=not missing and difference["interval"][0]>0 and difference["mean"]>0)


def subsets(rows):
    result = {}
    for region in ("all","away","plateau"):
        part = {}
        for arm in ("shipped","continuous",*ARMS):
            samples = [r["parts"][arm][region] for r in rows]
            q = [x["p95"] for x in samples if x["p95"] is not None]
            part[arm] = dict(pairs=sum(x["n"] for x in samples),tail=sum(x["tail"] for x in samples),
                             supported=len(q),median_clip_p95=float(np.median(q)) if q else None)
        if len({(v["pairs"],v["supported"]) for v in part.values()})!=1:
            raise ValueError("Unpaired regions")
        result[region] = part
    return result


def motion_failures(scores):
    return sum("motion" in x["failed"] for x in scores["checks"].values())


def matched_motion(ref,scores):
    """Descriptive fallback audit only. Preserve the registered all-clip gate."""
    names = [k for k,v in scores["checks"].items() if k not in scores["fallback"]
             and "motion" not in v["missing"] and "motion" not in ref["checks"][k]["missing"]]
    return dict(clips=len(names),h10=sum("motion" in ref["checks"][n]["failed"] for n in names),
                h11=sum("motion" in scores["checks"][n]["failed"] for n in names))


def group(rows):
    report = {arm:check(rows,arm) for arm in ("continuous",*ARMS)}
    accuracy = exposure(rows)
    regions = subsets(rows)
    ref = report["continuous"]
    for arm in ARMS:
        scores = report[arm]
        failures = scores["failed"]
        missing = scores["missing"]
        scores["fallback"] = [r["clip"] for r in rows if r["gains"][arm]["gain"] is None]
        scores["matched_motion"] = matched_motion(ref,scores)
        if scores["fallback"]:
            missing.append("shot support")
        if motion_failures(scores)>motion_failures(ref):
            failures.append("more motion failures vs H10")
        x,y = scores["candidate"]["contrast"],ref["candidate"]["contrast"]
        if x is not None and y is not None and x>y:
            failures.append("contrast vs H10")
        if arm=="blind" and not accuracy["passed"]:
            failures.append("exposure estimate")
        scores["passed"] = not (failures or missing)
    away = regions["away"]
    protected = report["known"]["original_low"]==0
    return dict(checks=report,exposure=accuracy,subsets=regions,
                lower_non_crossing_tail_with_protection=protected and away["known"]["tail"]<away["continuous"]["tail"])


def summarize(rows,previous):
    if len(rows)!=20 or len(previous)!=20 or {r["clip"] for r in rows}!=set(previous):
        raise ValueError("Incomplete panel")
    merged = []
    for row in rows:
        old = previous[row["clip"]]
        if (row["recorded_ev"]!=old["ev"] or
                any(row[k]!=old[k] for k in ("shipped","scene","look","n","sat"))):
            raise ValueError("Reference drift")
        merged.append(dict(row,continuous=old["continuous"]))
    return {key:group([r for r in merged if key=="pooled" or r["look"]==key])
            for key in ("pooled","aces1","aces2")}


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("data",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    result = summarize(list(map(json.loads,args.data.read_bytes().splitlines())),prior())
    with args.out.open("x") as f:
        json.dump(result,f,indent=2,allow_nan=False)
