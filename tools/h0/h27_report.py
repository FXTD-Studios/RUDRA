"""Summaries for the H27 transition and local contrast diagnosis."""
import argparse
import json
from pathlib import Path

import numpy as np

from tools.h0.h27_tradeoff import BASE, REG, EVENTS, a, count


def group(data,mask):
    x = {k:v[mask] for k,v in data.items()}
    def bins(k,names):
        return {name:count(x[k]==i) for i,name in enumerate(names)}
    labels = ("unsupported","improved","worse","flat")
    left = np.where((x["changed"]&2)!=0,x["left"],9)
    right = np.where((x["changed"]&1)!=0,x["right"],9)
    d = np.minimum(left,right)
    both = (x["left"]<9)&(x["right"]<9)
    diff = x["right"]-x["left"]
    return dict(pairs=len(d),activity=bins("active",("disabled","enter","leave","enabled")),
                changed=bins("changed",("neither","right","left","both")),
                nearest={str(i):count(d==i) for i in range(10) if count(d==i)},
                distance_step=dict(closer=count(both&(diff<0)),same=count(both&(diff==0)),
                                   farther=count(both&(diff>0)),unavailable=count(~both)),
                eighth=count(abs(abs(x["step"])-.125)<=.001),
                motion=count(x["motion"]),moving=count(x["moving"]),
                motion_and_improved=count(x["motion"] & (x["spatial"]==1)),
                primary=bins("spatial",labels),positive=bins("all_edges",labels))


def report(folder):
    meta = json.loads((folder/"verified.json").read_bytes())
    if meta["registration"]!=a.screen.digest(REG) or meta["baseline"]!=a.screen.digest(BASE/"rows.jsonl"):
        raise ValueError("Baseline drift")
    rows = [r for r in meta["rows"] if r["n"]>=50]
    if len(rows)!=42 or len(meta["rows"])!=50 or set(meta["hashes"])!={r["clip"] for r in rows}:
        raise ValueError("Incomplete data")
    samples = []
    views = {}
    for r in rows:
        clip = r["clip"]
        path = folder/(clip+".npz")
        if a.screen.digest(path)!=meta["hashes"][clip]:
            raise ValueError(clip)
        with np.load(path,allow_pickle=False) as f:
            x = dict(f)
        if any(count(x["event"]==i)!=r[k] for i,k in enumerate(EVENTS)):
            raise ValueError("Transition counts")
        samples.append(x)
        views[clip] = {k:group(x,x["event"]==i) for i,k in enumerate(EVENTS) if i in (1,2)}
    pooled = {k:np.concatenate([v[k] for v in samples]) for k in samples[0]}
    totals = {k:group(pooled,pooled["event"]==i) for i,k in enumerate(EVENTS)}
    if any(v["pairs"]!=meta["totals"][k] for k,v in totals.items()):
        raise ValueError("Totals")
    looks = np.concatenate([np.full(len(x["event"]),row["look"])
                            for row,x in zip(rows,samples,strict=True)])
    by_look = {look:{k:group(pooled,(pooled["event"]==i)&(looks==look))
                     for i,k in enumerate(EVENTS)} for look in a.LOOKS}
    return dict(verified=a.screen.digest(folder/"verified.json"),totals=totals,views=views,
                by_look=by_look)


if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("folder",type=Path)
    parser.add_argument("out",type=Path)
    args=parser.parse_args()
    a.screen.dump(args.out,report(args.folder))
