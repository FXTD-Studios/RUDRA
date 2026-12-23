"""Gate H9 before any interpretation of per-version results."""
import argparse
from collections import defaultdict
import json
from pathlib import Path

import numpy as np


def endpoint(p):
    return dict(error=p["primary"]["mae_median"],contrast=p["contrast_error_p95_stops"],
                hue=p["median_itp_hue_degrees"],colour=p["median_colour_only_de_itp"],
                **{"pu"+ev:p["raw_pu"][ev]["db"] for ev in ("-3","0","3")})


def per_scene(rows, arm):
    groups = defaultdict(list)
    for r in rows:
        groups[r["scene"]].append(endpoint(r[arm]["picture"]))
    result = {}
    for scene,records in sorted(groups.items()):
        result[scene] = {k:float(np.mean([v[k] for v in records])) if all(v[k] is not None for v in records)
                         else None for k in records[0]}
    return result


def aggregate(values):
    return {k:float(np.mean([x[k] for x in values.values()])) if all(x[k] is not None for x in values.values())
            else None for k in next(iter(values.values()))}


def temporal(a,b):
    failed, missing = [], []
    for k,x in a["bands"].items():
        y = b["bands"][k]
        if y["pairs"] != x["pairs"]:
            failed.append("coverage "+k)
        if y["result"]=="FAIL" and (k=="highlights" or x["result"]!="FAIL"):
            failed.append("flicker "+k)
        if y["result"]=="NOT_MEASURED" or x["result"]=="NOT_MEASURED":
            if k=="highlights":
                missing.append("highlights")
        elif y["p95"] > x["p95"]+.01+1e-12:
            failed.append("worse "+k)
    if min(a["motion_pairs"],b["motion_pairs"]) < 1000:
        missing.append("motion")
    elif b["motion"] > a["motion"]+.02:
        failed.append("motion")
    return dict(failed=failed,missing=missing)


def check(rows, arm):
    base, new = (per_scene(rows, k) for k in ("shipped",arm))
    a,b = aggregate(base),aggregate(new)
    missing,failed = [],[]
    for k in a:
        if None in (a[k],b[k]):
            missing.append(k)
        elif k.startswith("pu") and b[k] < a[k]-.10:
            failed.append(k)
        elif k in ("contrast","hue","colour") and b[k] > a[k]:
            failed.append(k)
    if len(base) < 8:
        missing.append("scenes")
    if None in (a["error"], b["error"]) or a["error"] <= 0:
        raise ValueError("Invalid primary measurement")
    reduction = 1-b["error"]/a["error"]
    if b["error"] > .8*a["error"]:
        failed.append("gain")
    diff = np.array([base[k]["error"]-new[k]["error"] for k in base])
    samples = np.random.default_rng(20261216).choice(diff,size=(20000,len(diff))).mean(axis=1)
    bounds = np.percentile(samples,[2.5,97.5]).tolist()
    if bounds[0] <= 0:
        failed.append("interval")
    coverage = sum(r[arm]["active"] for r in rows)/sum(r["n"] for r in rows)
    if coverage < .50:
        failed.append("coverage")
    changed = [r for r in rows if r[arm]["changed"]]
    losses = [r["clip"] for r in changed if endpoint(r[arm]["picture"])["pu0"] <
              endpoint(r["shipped"]["picture"])["pu0"]-1]
    if not changed or len(losses)/len(changed) >= .02:
        failed.append("large losses")
    low = sum(r[arm]["original_low"] for r in rows)
    if low:
        failed.append("protected")
    checks = {r["clip"]:temporal(r["shipped"],r[arm]) for r in rows}
    if any(v["failed"] for v in checks.values()):
        failed.append("temporal")
    if any(v["missing"] for v in checks.values()):
        missing.append("temporal")
    return dict(clips=len(rows),scenes=len(base),baseline=a,candidate=b,reduction=reduction,interval=bounds,
                active=coverage,changed=len(changed),losses=losses,original_low=low,checks=checks,
                failed=failed,missing=missing,passed=not (failed or missing))


def report(rows):
    if len(rows)!=20 or len({r["clip"] for r in rows})!=20:
        raise ValueError("Incomplete panel")
    result = {}
    for group in ("pooled","aces1","aces2"):
        subset = [r for r in rows if group=="pooled" or r["look"]==group]
        result[group] = {k:check(subset,k) for k in ("version","metadata")}
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("data",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    result = report(list(map(json.loads,args.data.read_bytes().splitlines())))
    with args.out.open("x") as f:
        json.dump(result,f,allow_nan=False,indent=2)
