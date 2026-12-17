"""Summarize the two registered H17 failure groups, retaining missing counts."""
import argparse
import json
from pathlib import Path

from tools.h0.h17_still import ARMS, BASE, FLAGS, REG, a, qa, verify


def total(group):
    result = dict(views=len(group))
    for k in ("valid","invalid","moving"):
        result[k] = sum(g[k] for g in group.values())
    for arm in ARMS:
        data = [g[arm] for g in group.values()]
        result[arm] = {k:sum(d[k] for d in data) for k in
                       ("excess","residual_high","output_high","output_moving","output_off","output_both")}
        result[arm]["excess_overlap"] = {k:sum(d["excess_overlap"][k] for d in data) for k in FLAGS}
    return result


def report(out, *, audit=False):
    path = out/("raw.jsonl" if audit else "rows.jsonl")
    if audit:
        rows = [json.loads(line) for line in path.read_text().splitlines()]
        old = [json.loads(line) for line in BASE.read_text().splitlines()]
        if len(rows)!=50 or a.screen.digest(BASE)!=json.loads(BASE.with_name("result.json").read_bytes())["rows"]:
            raise ValueError("Incomplete or changed baseline")
        mismatches = []
        for row,baseline in zip(rows,old,strict=True):
            if any(row[k]!=baseline[k] for k in ("clip","scene","look","n")):
                raise ValueError("Panel mismatch")
            if row["n"]<50:
                continue
            for band in qa.BANDS:
                for arm in ARMS:
                    item = row["bands"][band][arm]
                    g = item["gate"]
                    orig = baseline[arm]["bands"][band]
                    if g!=orig:
                        mismatches.append(dict(clip=row["clip"],band=band,arm=arm,actual=g,expected=orig))
                    item["drift"] = g["p95"]-orig["p95"] if g["pairs"] and orig["pairs"] else None
        return dict(raw=a.screen.digest(path),registration=a.screen.digest(REG),baseline=a.screen.digest(BASE),
                    mismatches=mismatches,matched_bands=summarize(rows,{m["band"] for m in mismatches}))
    checks = json.loads((out/"verified.json").read_bytes())
    for k,p in (("rows",path),("registration",REG),("baseline",BASE)):
        if a.screen.digest(p)!=checks[k]:
            raise ValueError(k)
    rows = [json.loads(line) for line in path.read_text().splitlines()]
    for row,line in zip(rows,BASE.read_text().splitlines(),strict=True):
        verify(row,json.loads(line))
    return summarize(rows,set())


def summarize(rows,excluded):
    result = {}
    for band in qa.BANDS:
        if band in excluded:
            continue
        group = {r["clip"]:r["bands"][band] for r in rows if r["n"]>=50}
        eligible = {}
        focus = {}
        for clip,g in group.items():
            base,trial = (g[k]["gate"] for k in ("shipped","extended"))
            if "NOT_MEASURED" in (base["result"],trial["result"]):
                continue
            eligible[clip] = g
            if ((band=="clipped" and base["result"]!="FAIL" and trial["result"]=="FAIL") or
                    (band=="highlights" and trial["p95"]>base["p95"]+.01+1e-12)):
                focus[clip] = g
        result[band] = dict(measured=total(eligible),missing=sorted(group.keys()-eligible.keys()),
                            max_drift=max((abs(g[k]["drift"] or 0) for g in group.values() for k in ARMS),default=None))
        if band in ("clipped","highlights"):
            result[band].update(focus=total(focus),views=list(focus))
    return result


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    parser.add_argument("--audit",action="store_true")
    args = parser.parse_args()
    print(json.dumps(report(args.out,audit=args.audit),indent=2))
