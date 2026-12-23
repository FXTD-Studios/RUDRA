"""Trace H25 contrast changes to distance from a constrained gain run."""
import json
from pathlib import Path

import numpy as np

from tools.h0 import h25_coordinate as prev
from tools.h0.h25_coordinate import a, h21, h23, load, count

BASE = prev.BASE.parent/"h25_coordinate"
REG = a.REG.with_name("h26_range_1_5.json")


def distance(seed,active,links):
    n = len(active)
    d = np.where(seed & active,0,n)
    for indices,step in ((range(1,n),-1),(range(n-2,-1,-1),1)):
        for i in indices:
            j = i+step
            d[i] = np.where(active[i],np.minimum(d[i],d[j]+(~links[min(i,j)])),n)
    return d


def trace(arrays,old):
    light,codes,frames,truth = arrays
    outputs,enabled,_ = prev.render(arrays)
    links = h21.prev.link_sets(frames,codes)["luma"]
    seed = np.any(outputs["direction"]!=outputs["luma"],axis=-1)
    d = distance(seed,enabled,links)[4]
    use = a.primary(frames[4],truth[4])
    changed = np.any(outputs["coordinated"][4]!=outputs["direction"][4],axis=-1)
    masks = dict(seed=d==0,one=d==1,two=d==2,far=(d>=3)&(d<len(frames)),none=d==len(frames))
    groups = {k:dict(primary=count(m&use),changed=count(m&use&changed)) for k,m in masks.items()}
    def edges(values,combine):
        return np.concatenate([combine(v[:-1],v[1:])[u[:-1]&u[1:]]
                               for v,u in ((values,use),(values.T,use.T))])
    scores = {}
    for k in ("direction","coordinated"):
        residual = np.log2(np.maximum(outputs[k][4] @ a.h.W,1e-6))-np.log2(np.maximum(truth[4] @ a.h.W,1e-6))
        scores[k] = edges(residual,lambda x,y:abs(x-y))
        if abs(np.quantile(scores[k],.95)-old[k]["picture"]["contrast_error_p95_stops"])>1e-8:
            raise ValueError("Contrast replay drift")
    threshold = np.quantile(scores["direction"],.95)
    new = (scores["direction"]<=threshold)&(scores["coordinated"]>threshold)
    touch = edges(changed & (d>0)&(d<len(frames)),np.logical_or)
    return dict(groups=groups,edges=len(new),h23=float(threshold),
                h25=float(np.quantile(scores["coordinated"],.95)),new=count(new),touch=count(touch&new))


def inputs(root):
    meta=json.loads((BASE/"result.json").read_bytes())
    for k,p in (("manifest",root/"manifest.json"),("rows",BASE/"rows.jsonl")):
        if a.screen.digest(p)!=meta[k]:
            raise ValueError(k)
    manifest=json.loads((root/"manifest.json").read_bytes())["rows"]
    rows=list(map(json.loads,(BASE/"rows.jsonl").read_text().splitlines()))
    if len(rows)!=50 or any(any(r[k]!=v for k,v in m.items()) for r,m in zip(rows,manifest,strict=True)):
        raise ValueError("Panel drift")
    return meta,manifest,rows


if __name__=="__main__":
    import argparse
    parser=argparse.ArgumentParser()
    parser.add_argument("root",type=Path)
    parser.add_argument("out",type=Path)
    args=parser.parse_args()
    meta,_,rows=inputs(args.root)
    results={r["clip"]:trace(load(args.root/r["clip"]/"inputs",r["hashes"]),r)
             for r in rows if r["clip"] in ("00_aces2","19_aces2")}
    if len(results)!=2:
        raise ValueError("Incomplete trace")
    a.screen.dump(args.out,dict(registration=a.screen.digest(REG),baseline=meta["rows"],results=results))
