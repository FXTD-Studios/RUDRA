"""H26 short-range propagation on H25's fixed panel. Requires privileged inputs."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0.h26_trace import BASE, REG, a, h21, h23, load, count, distance, inputs, prev
from tools.h0.h25_coordinate import h22, prior
from tools.h0.h24_intervals import bounds

ARMS = ("luma","coordinated","near","fade")


def shorten(light,links,enabled,gain,full,cuts,*,distances=None):
    near,fade = gain.copy(),gain.copy()
    edges = sorted(set(cuts)|{0,len(light)})
    for start,end in zip(edges,edges[1:]):
        shot = slice(start,end)
        active = enabled[shot]
        take = (active[1:]^active[:-1]).any(axis=0)
        if not take.any():
            continue
        valid = active[:,take]
        conn = links[start:end-1,take]
        lo,hi = bounds(light[shot][:,take],valid,conn,True,True)
        original = gain[shot][:,take]
        ev = np.where(valid,np.log2(original),0.)
        limited = np.clip(ev,lo,hi)
        d = distance(abs(limited-ev)>1e-12,valid,conn)
        if distances is not None:
            distances[shot][:,take] = d
        total = np.log2(full[shot][:,take])
        soft = np.copysign(np.maximum(0.,abs(total-ev)-.125*d),total-ev)
        for result,target in ((near,np.where(d<=1,total,limited)),(fade,ev+soft)):
            adjusted = np.clip(target,lo,hi)
            final = np.where(valid & (abs(adjusted-ev)>1e-12),np.exp2(adjusted),original)
            if np.any(conn & valid[1:] & (abs(np.diff(final,axis=0))>1e-9)):
                raise ValueError("Gain changed within a run")
            result[shot][:,take] = final
    return near,fade


def render(arrays,cuts=(0,),*,distances=None):
    light,codes,frames,_ = arrays
    links = h21.prev.link_sets(frames,codes,cuts)["luma"]
    activity,stats,gains = {},{},{}
    def rule(name,connected,enabled,gain,edges):
        if name=="luma":
            return gain
        if not gains:
            full,_ = prev.coordinate(light,connected,enabled,gain,edges)
            near,fade = shorten(light,connected,enabled,gain,full,edges,distances=distances)
            gains.update(coordinated=full,near=near,fade=fade)
        return gains[name]
    outputs = prior.render(*arrays,cuts=cuts,link_sets={k:links for k in ARMS},activity=activity,gain_rule=rule)
    enabled = activity["coordinated"]
    for k in ARMS:
        if not np.array_equal(enabled,activity[k]):
            raise ValueError("Eligibility drift")
        if k=="luma":
            continue
        fallback = h23.enforce(light,outputs[k],links,enabled,cuts)
        stats[k] = count(fallback[0])+count(fallback[1:] & ~links)
    return outputs,enabled,stats


def evaluate(root,row,old,historical,*,renderer=render,arms=ARMS):
    if any(row[k]!=historical[k] for k in row):
        raise ValueError("Panel drift")
    if row["n"]<50:
        return row
    arrays = load(root/row["clip"]/"inputs",row["hashes"])
    outputs,enabled,stats = renderer(arrays)
    result = a.measure(*arrays,arms=arms,candidates=outputs)
    for k in ("shipped","luma","coordinated"):
        x,y = result[k],old[k]
        if (x["bands"]!=y["bands"] or x["motion_pairs"]!=y["motion_pairs"] or
                (x["motion_pairs"] and abs(x["motion"]-y["motion"])>1e-9)):
            raise ValueError((row["clip"],k,"control drift"))
        before,after = (a.h9_report.endpoint(v["picture"]) for v in (x,y))
        for metric,value in before.items():
            if value!=after[metric] and (None in (value,after[metric]) or abs(value-after[metric])>1e-8):
                raise ValueError((row["clip"],k,metric))
    _,codes,frames,_ = arrays
    _,bright = h21.probe(codes,h21.prev.link_sets(frames,codes)["luma"])
    info = h22.diagnose(arrays,outputs,enabled,bright,historical["diagnosis"])
    for band in ("clipped","bright"):
        for subset,arms in info[band].items():
            if any(arms[k]!=old["diagnosis"][band][subset][k] for k in ("shipped","luma","coordinated")):
                raise ValueError("H25 attribution drift")
    return dict(row,**result,diagnosis=info,fallback=stats)


def report(rows,meta,*,arms=ARMS):
    if len(rows)!=50 or len({r["clip"] for r in rows})!=50 or len(meta["focus"])!=5:
        raise ValueError("Incomplete panel")
    results = {}
    for look in a.LOOKS:
        group = [r for r in rows if r["look"]==look and r["n"]>=50]
        results[look] = {k:a.h9_report.check(group,k) for k in arms}
    totals = {}
    for band in ("clipped","bright"):
        group = [r["diagnosis"][band] for r in rows if r["n"]>=50 and
                 (band=="bright" or r["clip"] in meta["focus"])]
        totals[band] = {subset:{k:{metric:sum(x[subset][k][metric] for x in group)
                        for metric in group[0][subset][k]} for k in group[0][subset]}
                        for subset in group[0]}
    passed = {k:all(g[k]["passed"] for g in results.values()) and
              all(t["all"][k]["error"]<meta["totals"][band]["all"]["luma"]["error"]
                  for band,t in totals.items()) for k in arms}
    return dict(results=results,focus=meta["focus"],totals=totals,passed=passed)


def main(root,out):
    a.cv2.setNumThreads(1)
    meta,manifest,old = inputs(root)
    historical=list(map(json.loads,(h22.BASE/"rows.jsonl").read_text().splitlines()))
    out.mkdir()
    rows = []
    with (out/"rows.jsonl").open("x") as f, ThreadPoolExecutor(2) as pool:
        for row in pool.map(lambda job:evaluate(root,*job),zip(manifest,old,historical,strict=True)):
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
