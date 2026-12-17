"""H24 offline feasibility on H23's three failed views. Uses gate masks and HDR."""
import argparse
import json
from pathlib import Path

import numpy as np

from tools.h0 import h23_direction as prev
from tools.h0.h23_direction import a, count, h21, load

BASE = prev.BASE.parent/"h23_direction"
REG = a.REG.with_name("h24_intervals_1_5.json")


def bounds(light,active,link,cap,direction):
    lo = np.where(active,-2.,0.)
    hi = -lo
    if cap:
        hi[active] = np.minimum(hi[active],np.log2(1000/light[active].max(-1)))
    if direction:
        delta = np.diff(prev.log_y(light).astype(float),axis=0)
        switch = active[1:]^active[:-1]
        for s,d in ((slice(1,None),delta),(slice(None,-1),-delta)):
            m = switch & active[s]
            lo[s] = np.where(m & (d>=0),np.maximum(lo[s],-.9*d),lo[s])
            hi[s] = np.where(m & (d<=0),np.minimum(hi[s],-.9*d),hi[s])
    for i,m in enumerate(link):
        lo[i+1] = np.where(m,np.maximum(lo[i],lo[i+1]),lo[i+1])
        hi[i+1] = np.where(m,np.minimum(hi[i],hi[i+1]),hi[i+1])
    for i in range(len(link)-1,-1,-1):
        lo[i] = np.where(link[i],lo[i+1],lo[i])
        hi[i] = np.where(link[i],hi[i+1],hi[i])
    if np.any(lo>hi):
        raise ValueError("Empty run domain")
    return lo,hi


def solve(lo,hi,link,motion,need,limit,preferred):
    """Run domains must already be intersected across linked samples.

    A failed prefix forces at least one broken edge. Drop its final edge,
    restarting from the full next domain. Successive infeasible prefixes
    have disjoint edges, so their count is attainable and minimal.
    """
    inside = motion & link & (abs(need)>limit)
    external = motion & ~link
    lower,upper = need-limit,need+limit
    impossible = external & ((hi[1:]-lo[:-1]<lower)|(lo[1:]-hi[:-1]>upper))
    left,right = lo.copy(),hi.copy()
    keep = external.copy()
    for i,m in enumerate(link):
        l = np.maximum(lo[i+1],left[i]+lower[i])
        r = np.minimum(hi[i+1],right[i]+upper[i])
        keep[i] &= l<=r
        left[i+1] = np.where(m,left[i],np.where(keep[i],l,lo[i+1]))
        right[i+1] = np.where(m,right[i],np.where(keep[i],r,hi[i+1]))
    gain = np.clip(preferred,left,right)
    for i in range(len(link)-1,-1,-1):
        l = np.maximum(left[i],gain[i+1]-upper[i])
        r = np.minimum(right[i],gain[i+1]-lower[i])
        gain[i] = np.where(link[i],gain[i+1],np.where(keep[i],np.clip(gain[i],l,r),gain[i]))
    failures = inside | (external & ~keep)
    errors = abs(np.diff(gain,axis=0)-need)
    if (np.any((gain<lo-1e-10)|(gain>hi+1e-10)) or
            np.any(np.diff(gain,axis=0)[link]!=0) or
            np.any(errors[motion & ~failures]>limit+1e-10) or
            np.any(errors[failures]<limit-1e-10)):
        raise ValueError("Witness inconsistent")
    return gain,dict(internal=count(inside),impossible=count(impossible),
                     joint=count(failures)-count(inside)-count(impossible),
                     minimum=count(failures),p95=float(np.quantile(errors[motion],.95)))


def loglight(p):
    return np.log2(np.maximum(p @ a.h.W,.005))


def evaluate(root,row,old):
    if any(row[k]!=old[k] for k in row):
        raise ValueError("Manifest drift")
    arrays = load(root/row["clip"]/"inputs",row["hashes"])
    light,codes,frames,truth = arrays
    outputs,active,_,_ = prev.render(arrays)
    link = h21.prev.link_sets(frames,codes)["luma"]
    primary = a.primary(frames,truth)
    ref = loglight(truth)
    motion = primary[1:] & primary[:-1] & (abs(np.diff(ref,axis=0))>.10)
    # Keep entire nine-frame timelines at every coordinate with measured motion.
    take = motion.any(axis=0)
    motion,link,active,ref,light = [x[:,take] for x in (motion,link,active,ref,light)]
    outputs = {k:v[:,take] for k,v in outputs.items()}
    if np.any((light @ a.h.W)[primary[:,take]]<.020):
        raise ValueError("Log floor could bind")
    logs = {k:loglight(x) for k,x in dict(shipped=light,**outputs).items()}
    errors = {k:abs(np.diff(x-ref,axis=0)) for k,x in logs.items()}
    limit = old["shipped"]["motion"]+.02
    def score(err):
        v = err[motion]
        return dict(pairs=len(v),p95=float(np.quantile(v,.95)),above=count(v>limit))
    scores = {k:score(e) for k,e in errors.items()}
    for k,v in scores.items():
        if v["pairs"]!=old[k]["motion_pairs"] or abs(v["p95"]-old[k]["motion"])>1e-9:
            raise ValueError((row["clip"],k,v))
    switch = active[1:]^active[:-1]
    changed = np.any(outputs["direction"]!=outputs["luma"],axis=-1)
    failed = motion & (errors["direction"]>limit)
    new = failed & (errors["luma"]<=limit)
    groups = dict(switch=switch,linked=link,adjacent=active[1:] & active[:-1] & ~link,
                  disabled=~active[1:] & ~active[:-1] & ~link)
    split = {k:dict(pairs=count(m & motion),above=count(m & failed),new=count(m & new),
                    one=count(m & new & (changed[:-1]^changed[1:])),
                    both=count(m & new & changed[:-1] & changed[1:])) for k,m in groups.items()}
    if sum(g["pairs"] for g in split.values())!=count(motion) or any(
            g["one"]+g["both"]!=g["new"] for g in split.values()):
        raise ValueError("Partition drift")
    needed = np.diff(ref-logs["shipped"],axis=0)
    models = {}
    for key,cap,direction in (("gain",False,False),("cap",True,False),
                              ("direction",False,True),("full",True,True)):
        lo,hi = bounds(light,active,link,cap,direction)
        gain,models[key] = solve(lo,hi,link,motion,needed,limit,logs["direction"]-logs["shipped"])
    def rounded(gain):
        witness = light.copy()
        p = light[active]
        scaled = p*np.exp2(gain[active,None])
        if np.any(scaled>1000+1e-8):
            raise ValueError("Cap violation")
        witness[active] = a.h.requantize(p,scaled)
        reverted = prev.enforce(light,witness,link,active,(0,))
        if (not np.isfinite(witness).all() or np.any(witness[active]>a.h.LIMIT) or
                np.any(witness[~active]!=light[~active]) or
                np.any(active & (frames[:,take].max(-1)<=165))):
            raise ValueError("Invalid rounded witness")
        return score(abs(np.diff(loglight(witness)-ref,axis=0))),count(reverted)
    scores["rounded"],reverted = rounded(gain)
    reserve,models["headroom"] = solve(lo,hi,link,motion,needed,limit-.001,
                                       logs["direction"]-logs["shipped"])
    scores["headroom"],extra_reverted = rounded(reserve)
    return dict(clip=row["clip"],limit=limit,scores=scores,split=split,models=models,
                reverted_samples=reverted,headroom_reverted=extra_reverted,switches=count(switch))


def main(root,out):
    meta = json.loads((BASE/"result.json").read_bytes())
    for k,p in (("manifest",root/"manifest.json"),("rows",BASE/"rows.jsonl")):
        if a.screen.digest(p)!=meta[k]:
            raise ValueError(k)
    names = {k for g in meta["results"].values() for k,v in g["direction"]["checks"].items()
             if "motion" in v["failed"]}
    rows = json.loads((root/"manifest.json").read_bytes())["rows"]
    old = list(map(json.loads,(BASE/"rows.jsonl").read_text().splitlines()))
    results = [evaluate(root,r,o) for r,o in zip(rows,old,strict=True) if r["clip"] in names]
    if len(results)!=3 or {r["clip"] for r in results}!=names:
        raise ValueError("Panel drift")
    a.screen.dump(out,dict(registration=a.screen.digest(REG),manifest=meta["manifest"],
                           amendment=a.screen.digest(REG.with_name("h24_headroom_1_5.txt")),
                           baseline=meta["rows"],results=results))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    main(args.root,args.out)
