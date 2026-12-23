"""Summarize H18 using fixed historical cohorts, plus all measured views."""
import argparse
import json
from pathlib import Path

from tools.h0.h18_paired import CASES, GROUPS, a, qa, h17, REG


def focus(old,band):
    base,trial = [old[k]["bands"][band] for k in ("shipped","extended")]
    if "NOT_MEASURED" in (base["result"],trial["result"]):
        return False
    if band=="clipped":
        return base["result"]=="PASS" and trial["result"]=="FAIL"
    return band=="highlights" and trial["p95"]>base["p95"]+.01+1e-12


def aggregate(group):
    result = dict(views=len(group),valid=sum(g["valid"] for g in group.values()),
                  invalid=sum(g["invalid"] for g in group.values()),
                  stable=sum(g["valid"]-g["moving"] for g in group.values()),
                  shipped_excess=sum(g["shipped"]["excess"] for g in group.values()))
    for case in CASES:
        items = {k:v["cases"][case] for k,v in group.items()}
        result[case] = dict(excess=sum(v["excess"] for v in items.values()),
                            failed=[k for k,v in items.items() if v["gate"]["result"]=="FAIL"],
                            worse=[k for k,v in items.items() if
                                   v["gate"]["p95"]>group[k]["shipped"]["gate"]["p95"]+.01+1e-12],
                            partition={g:sum(v["partition"][g] for v in items.values()) for g in GROUPS})
    return result


def report(out):
    checks = json.loads((out/"verified.json").read_bytes())
    for key,path in (("registration",REG),("baseline",h17.BASE),("rows",out/"rows.jsonl"),
                     ("manifest",out/"manifest.json")):
        if a.screen.digest(path)!=checks[key]:
            raise ValueError(key)
    rows = list(map(json.loads,(out/"rows.jsonl").read_text().splitlines()))
    old = list(map(json.loads,h17.BASE.read_text().splitlines()))
    manifest = json.loads((out/"manifest.json").read_bytes())["rows"]
    result = {"drift":{}}
    for r,m,o in zip(rows,manifest,old,strict=True):
        if any(r[k]!=v for k,v in m.items()) or r["clip"]!=o["clip"]:
            raise ValueError("Changed manifest")
        if r.get("drift"):
            result["drift"][r["clip"]] = r["drift"]
    for band in qa.BANDS:
        group = {r["clip"]:r["bands"][band] for r in rows if r["n"]>=50}
        eligible = {k:v for k,v in group.items() if v["extended"]["gate"]["result"]!="NOT_MEASURED"}
        result[band] = dict(measured=aggregate(eligible),missing=sorted(group.keys()-eligible.keys()))
        if band in ("clipped","highlights"):
            names = [o["clip"] for o in old if o["n"]>=50 and focus(o,band)]
            if len(names)!={"clipped":5,"highlights":16}[band]:
                raise ValueError("Changed focus")
            result[band].update(focus=aggregate({k:eligible[k] for k in names}),views=names)
    return result


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    print(json.dumps(report(parser.parse_args().out),indent=2))
