"""H23: project a shared gain onto both shipped-direction constraints."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0 import h22_gain as h22
from tools.h0.h22_gain import a, h21, prior, load, QA, count

REG = a.REG.with_name("h23_direction_1_5.json")
BASE = h22.BASE.parent/"h22_gain"
ARMS = ("luma","direction")


def log_y(images):
    return np.stack([np.log2(np.maximum(QA._luminance_2020(x,"rec2020"),1e-12)) for x in images])


def boundaries(active,links,cuts):
    switch = active[1:]^active[:-1]
    for i in cuts:
        if i:
            if links[i-1].any():
                raise ValueError("Link across cut")
            switch[i-1] = False
    if (links & switch).any():
        raise ValueError("Switch inside run")
    return switch


def project(log,links,active,gain,cuts):
    switch = boundaries(active,links,cuts)
    start = active.copy()
    start[1:] &= ~links
    delta = np.diff(log.astype(float),axis=0)
    # Positive means the active endpoint is brighter than its inactive neighbour.
    left = np.full(active.shape,np.nan)
    right = left.copy()
    left[1:] = np.where(switch & active[1:],delta,np.nan)
    right[:-1] = np.where(switch & active[:-1],-delta,np.nan)
    for i,m in enumerate(links):
        left[i+1] = np.where(m,left[i],left[i+1])
    for i in range(len(links)-1,-1,-1):
        right[i] = np.where(links[i],right[i+1],right[i])
    ev = np.log2(gain)
    limit = np.full_like(ev,np.inf)
    for d in (left,right):
        limit = np.minimum(limit,np.where(d*ev<=0,.9*abs(d),np.inf))
    changed = active & (abs(ev)>limit)
    output = gain.copy()
    output[changed] = np.exp2(np.copysign(limit[changed],ev[changed]))
    both = start & np.isfinite(left) & np.isfinite(right)
    stats = dict(runs=count(start),switches=count(switch),two_sided=count(both),
                 opposing=count(both & (left*right<0)),flat=count(start & ((left==0)|(right==0))),
                 reduced=count(start & changed),requested=float(abs(ev[active]).sum()))
    return output,stats


def enforce(light,out,links,active,cuts):
    switch = boundaries(active,links,cuts)
    expected = np.sign(np.diff(log_y(light),axis=0))

    def mismatches():
        return switch & (np.sign(np.diff(log_y(out),axis=0))!=expected)

    bad = mismatches()
    revert = np.zeros_like(active)
    revert[1:] |= bad & active[1:]
    revert[:-1] |= bad & active[:-1]
    for i,m in enumerate(links):
        revert[i+1] |= revert[i] & m
    for i in range(len(links)-1,-1,-1):
        revert[i] |= revert[i+1] & links[i]
    if revert.any():
        out[revert] = light[revert]
        if mismatches().any():
            raise ValueError("Post-rounding direction failure")
    return revert


def render(arrays,cuts=(0,)):
    light,codes,frames,_ = arrays
    links = h21.prev.link_sets(frames,codes,cuts)["luma"]
    _,bright = h21.probe(codes,links,cuts)
    active,stats = {},{}
    def rule(name,connected,enabled,gain,edges):
        if name=="luma":
            return gain
        bounded,counts = project(log_y(light),connected,enabled,gain,edges)
        stats.update(counts)
        stats["ev"] = abs(np.log2(bounded))
        return bounded
    out = prior.render(*arrays,cuts=cuts,link_sets={k:links for k in ARMS},activity=active,gain_rule=rule)
    enabled = active["direction"]
    if not np.array_equal(enabled,active["luma"]):
        raise ValueError("Eligibility drift")
    revert = enforce(light,out["direction"],links,enabled,cuts)
    stats["retained"] = float(stats.pop("ev")[enabled & ~revert].sum())
    stats["fallback"] = count(revert[0])+count(revert[1:] & ~links)
    return out,enabled,bright,stats


def evaluate(root,row,old,historical):
    if any(row[k]!=old[k] or row[k]!=historical[k] for k in row):
        raise ValueError("Panel drift")
    if row["n"]<50:
        return row
    arrays = load(root/row["clip"]/"inputs",row["hashes"])
    out,enabled,bright,stats = render(arrays)
    result = a.measure(*arrays,arms=ARMS,candidates=out)
    for k in ("shipped","luma"):
        x,y = result[k],old[k]
        if (x["bands"]!=y["bands"] or x["motion_pairs"]!=y["motion_pairs"] or
                (x["motion_pairs"] and abs(x["motion"]-y["motion"])>1e-9)):
            raise ValueError((row["clip"],k,"control drift"))
    info = h22.diagnose(arrays,out,enabled,bright,historical["diagnosis"])
    for band in ("clipped","bright"):
        for subset,arms in info[band].items():
            if any(arms[k]!=old["diagnosis"][band][subset][k] for k in ("shipped","luma")):
                raise ValueError("H22 attribution drift")
    return dict(row,**result,diagnosis=info,constraints=stats)


def report(rows,meta):
    if len(rows)!=50 or len({r["clip"] for r in rows})!=50 or len(meta["focus"])!=5:
        raise ValueError("Incomplete panel")
    results = {}
    for look in a.LOOKS:
        group = [r for r in rows if r["look"]==look and r["n"]>=50]
        results[look] = {k:a.h9_report.check(group,k) for k in ARMS}
    totals = {}
    for band in ("clipped","bright"):
        group = [r["diagnosis"][band] for r in rows if r["n"]>=50 and
                 (band=="bright" or r["clip"] in meta["focus"])]
        totals[band] = {subset:{k:{metric:sum(x[subset][k][metric] for x in group)
                        for metric in group[0][subset][k]} for k in group[0][subset]}
                        for subset in group[0]}
    counts = [r["constraints"] for r in rows if r["n"]>=50]
    improved = all(t["all"]["direction"]["error"]<t["all"]["luma"]["error"] for t in totals.values())
    return dict(results=results,focus=meta["focus"],totals=totals,improved_both=improved,
                constraints={k:sum(x[k] for x in counts) for k in counts[0]},
                passed=improved and all(g["direction"]["passed"] for g in results.values()))


def main(root,out):
    a.cv2.setNumThreads(1)
    meta = json.loads((BASE/"result.json").read_bytes())
    paths = (root/"manifest.json",BASE/"rows.jsonl",h22.BASE/"rows.jsonl")
    for key,path in zip(("manifest","rows","baseline"),paths,strict=True):
        if a.screen.digest(path)!=meta[key]:
            raise ValueError(key)
    inputs = json.loads(paths[0].read_bytes())["rows"]
    old,historical = [list(map(json.loads,p.read_text().splitlines())) for p in paths[1:]]
    out.mkdir()
    rows = []
    with (out/"rows.jsonl").open("x") as f, ThreadPoolExecutor(2) as pool:
        for row in pool.map(lambda job:evaluate(root,*job),zip(inputs,old,historical,strict=True)):
            rows.append(row)
            print(json.dumps(row,allow_nan=False),file=f,flush=True)
            print(row["clip"],flush=True)
    a.screen.dump(out/"result.json",dict(manifest=meta["manifest"],baseline=meta["rows"],
        registration=a.screen.digest(REG),rows=a.screen.digest(out/"rows.jsonl"),**report(rows,meta)))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    main(args.root,args.out)
