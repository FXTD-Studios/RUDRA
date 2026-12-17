"""H12 diagnostic rollup. Counterfactual residuals are not render candidates."""
import argparse
import json
from pathlib import Path

from tools.h0.h12_motion import ARMS, history


def arm_summary(rows,arm):
    usable = [r for r in rows if r[arm]["new"]>0]
    total = sum(r[arm]["new"] for r in rows)
    removed = sum(r[arm]["removed"] for r in rows)
    tail = sum(r[arm]["residual"]["tail"] for r in rows)
    if any(r["shipped"]["tail"]+r[arm]["new"]-r[arm]["removed"]!=r[arm]["residual"]["tail"] for r in rows):
        raise ValueError("Unreconciled events")
    failures = sum(r[arm]["residual"]["p95"]>r["shipped"]["p95"]+.02 for r in rows)
    parts = {}
    for k in rows[0][arm]["components"]:
        items = [r[arm]["components"][k] for r in rows]
        rescued = sum(x["rescued"] for x in items)
        majority = sum(r[arm]["components"][k]["rescued"] > r[arm]["new"]/2 for r in usable)
        parts[k] = dict(rescued=rescued, share=rescued/total if total else None,
                        majority_clips=majority,maximum=max(x["maximum"] for x in items),
                        introduced=sum(x["introduced"] for x in items),
                        tail_without=sum(x["without"]["tail"] for x in items),
                        failures_without=sum(x["without"]["p95"]>r["shipped"]["p95"]+.02
                                             for r,x in zip(rows,items,strict=True)))
    return dict(tail=tail,new=total,removed=removed,clips_with_new=len(usable),
                zero_event_clips=len(rows)-len(usable),failures=failures,components=parts)


def decision(result):
    c = result["components"]
    w = c["weight"]
    return (w["rescued"]>result["new"]/2 and w["majority_clips"]>result["clips_with_new"]/2
            and w["rescued"]>max(c["cap"]["rescued"],c["rounding"]["rescued"]))


def summarize(rows,old):
    if len(rows)!=20 or len(old)!=20 or set(old)!={r["clip"] for r in rows}:
        raise ValueError("Unexpected panel")
    for r in rows:
        record = old[r["clip"]]
        if (r["gain"]!=record["gains"]["known"]["gain"] or r["shipped"]!=record["parts"]["shipped"]["all"]
                or r["matched"]!=(r["gain"] is not None and r["shipped"]["n"]>=1000)
                or any(r[a]["residual"]!=record["parts"][a]["all"] or r[a]["closure"]>1e-9 for a in ARMS)):
            raise ValueError("Panel differs from H11")
    use = [r for r in rows if r["matched"]]
    if len(use)!=14:
        raise ValueError("Changed matched coverage")
    result = {a:arm_summary(use,a) for a in ARMS}
    excluded = [dict(clip=r["clip"],fallback=r["gain"] is None,insufficient=r["shipped"]["n"]<1000)
                for r in rows if not r["matched"]]
    return dict(matched=len(use),excluded=excluded,pairs=sum(r["shipped"]["n"] for r in use),
                shipped_tail=sum(r["shipped"]["tail"] for r in use),
                max_closure=max(r[a]["closure"] for r in rows for a in ARMS),
                weight_leads=decision(result["known"]),**result)


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("data",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    result = summarize(list(map(json.loads,args.data.read_bytes().splitlines())),history())
    with args.out.open("x") as f:
        json.dump(result,f,indent=2,allow_nan=False)
