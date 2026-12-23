"""H25: coordinate constrained gain changes without scoring-time inputs."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0 import h23_direction as h23
from tools.h0.h23_direction import a, h21, h22, prior, load, count
from tools.h0.h24_intervals import bounds

REG = a.REG.with_name("h25_coordinate_1_5.json")
BASE = h23.BASE.parent/"h23_direction"
ARMS = ("luma","direction","coordinated")


def offsets(lo,hi,active,linked):
    """Minimum Lipschitz extension on disjoint time paths, one column per pixel."""
    if np.any(lo>hi) or np.any(linked & (active[:-1]!=active[1:])):
        raise ValueError("Invalid run domains")
    together = active[:-1] & active[1:]
    n = len(active)
    block = np.zeros_like(active,dtype=np.int32)
    index = np.zeros_like(block)
    block[1:] = np.cumsum(~together,axis=0)
    index[1:] = np.cumsum(~linked,axis=0)
    slope = np.zeros_like(lo,dtype=float)
    # Every pair of intervals bounds the slope by its gap / run distance.
    for i in range(n-1):
        j = slice(i+1,None)
        dist = index[j]-index[i]
        gap = np.maximum(lo[j]-hi[i],lo[i]-hi[j])
        same = block[j]==block[i]
        if np.any(same & (dist==0) & (gap>1e-10)):
            raise ValueError("Conflicting domains within a run")
        slope[i] = np.max(np.where(same,gap/np.maximum(1,dist),0.),axis=0).clip(min=0)
    for i,m in enumerate(together):
        slope[i+1] = np.where(m,np.maximum(slope[i],slope[i+1]),slope[i+1])
    for i in range(n-2,-1,-1):
        slope[i] = np.where(together[i],slope[i+1],slope[i])
    lower,upper = lo.copy(),hi.copy()
    for indices,step in ((range(1,n),-1),(range(n-2,-1,-1),1)):
        for i in indices:
            j = i+step
            m = together[min(i,j)]
            d = slope[i]*(~linked[min(i,j)])
            lower[i] = np.where(m,np.maximum(lower[i],lower[j]-d),lower[i])
            upper[i] = np.where(m,np.minimum(upper[i],upper[j]+d),upper[i])
    x = np.clip(np.zeros_like(lower),lower,upper)
    if (np.any(lower>upper+1e-9) or
            np.any(together & (abs(np.diff(x,axis=0))>slope[:-1]*(~linked)+1e-9))):
        raise ValueError("Invalid offset envelope")
    return x,slope


def coordinate(light,links,active,gain,cuts):
    result = gain.copy()
    stats = dict(blocks=0,positive_slope=0,changed_samples=0)
    edges = sorted(set(cuts)|{0,len(light)})
    for start,end in zip(edges,edges[1:]):
        shot = slice(start,end)
        conn = links[start:end-1]
        valid = active[shot]
        switch = valid[1:]^valid[:-1]
        # With no eligibility switch, the requested gain already satisfies all bounds.
        take = switch.any(axis=0)
        if not take.any():
            continue
        conn,valid = conn[:,take],valid[:,take]
        lo,hi = bounds(light[shot][:,take],valid,conn,True,True)
        initial = gain[shot][:,take]
        ev = np.where(valid,np.log2(initial),0.)
        delta,slope = offsets(lo-ev,hi-ev,valid,conn)
        changed = valid & (abs(delta)>1e-12)
        final = np.where(changed,np.exp2(np.clip(ev+delta,lo,hi)),initial)
        if np.any(conn & (abs(np.diff(final,axis=0))>1e-9)):
            raise ValueError("Gain changed within linked run")
        result[shot][:,take] = final
        first = valid.copy()
        first[1:] &= ~valid[:-1]
        stats["blocks"] += count(first)
        stats["positive_slope"] += count(first & (slope>1e-10))
        stats["changed_samples"] += count(changed)
    return result,stats


def render(arrays,cuts=(0,)):
    light,codes,frames,_ = arrays
    links = h21.prev.link_sets(frames,codes,cuts)["luma"]
    active,stats = {},{}
    def rule(name,connected,enabled,gain,edges):
        if name=="luma":
            return gain
        if name=="direction":
            return h23.project(h23.log_y(light),connected,enabled,gain,edges)[0]
        result,counts = coordinate(light,connected,enabled,gain,edges)
        stats.update(counts)
        return result
    outputs = prior.render(*arrays,cuts=cuts,link_sets={k:links for k in ARMS},activity=active,gain_rule=rule)
    enabled = active["luma"]
    for k in ARMS[1:]:
        if not np.array_equal(enabled,active[k]):
            raise ValueError("Changed eligibility")
        fallback = h23.enforce(light,outputs[k],links,enabled,cuts)
        stats[k+"_fallback"] = count(fallback[0])+count(fallback[1:] & ~links)
    return outputs,enabled,stats


def evaluate(root,row,old,historical):
    if any(row[k]!=old[k] or row[k]!=historical[k] for k in row):
        raise ValueError("Panel drift")
    if row["n"]<50:
        return row
    arrays = load(root/row["clip"]/"inputs",row["hashes"])
    outputs,enabled,stats = render(arrays)
    result = a.measure(*arrays,arms=ARMS,candidates=outputs)
    for k in ("shipped","luma","direction"):
        x,y = result[k],old[k]
        if (x["bands"]!=y["bands"] or x["motion_pairs"]!=y["motion_pairs"] or
                (x["motion_pairs"] and abs(x["motion"]-y["motion"])>1e-9)):
            raise ValueError((row["clip"],k,"control drift"))
    _,codes,frames,_ = arrays
    _,bright = h21.probe(codes,h21.prev.link_sets(frames,codes)["luma"])
    info = h22.diagnose(arrays,outputs,enabled,bright,historical["diagnosis"])
    for band in ("clipped","bright"):
        for subset,arms in info[band].items():
            if any(arms[k]!=v for k,v in old["diagnosis"][band][subset].items()):
                raise ValueError("H23 attribution drift")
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
    improved = all(t["all"]["coordinated"]["error"]<t["all"]["luma"]["error"] for t in totals.values())
    return dict(results=results,focus=meta["focus"],totals=totals,improved_both=improved,
                constraints={k:sum(x[k] for x in counts) for k in counts[0]},
                passed=improved and all(g["coordinated"]["passed"] for g in results.values()))


def main(root,out):
    a.cv2.setNumThreads(1)
    meta = json.loads((BASE/"result.json").read_bytes())
    h22meta = json.loads((h23.BASE/"result.json").read_bytes())
    if a.screen.digest(h23.BASE/"rows.jsonl")!=meta["baseline"]:
        raise ValueError("Changed H22 baseline")
    paths = (root/"manifest.json",BASE/"rows.jsonl",h22.BASE/"rows.jsonl")
    for key,path in zip(("manifest","rows","baseline"),paths,strict=True):
        if a.screen.digest(path)!=(h22meta if key=="baseline" else meta)[key]:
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

