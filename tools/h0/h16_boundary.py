"""Development-only H16 attribution and privileged correction."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0 import h15_residual as b
from tools.h0.h15_residual import a

REG = b.REG.with_name("h16_boundary_1_5.json")
ARMS = ("hard", "extended")
GROUPS = ("below", "up", "down", "sustained")


def endpoints(p,c,src,ref,use):
    direct = a.oracle(p,ref,src,c,False)
    p,c,src,ref = p[use],c[use],src[use],ref[use]
    terms = b.split(p,c,src,ref,direct[use])
    b.check(terms)
    peak, original = c.max(-1)/257., src.max(-1)
    y, mx = p @ a.h.W, p.max(-1)
    valid = (original>165) & (peak>165) & (y>0) & (mx<=1000)
    capped = np.zeros(len(y),bool)
    gain = np.exp2(np.log2(np.clip((ref[valid] @ a.h.W)/y[valid],.25,4.)))
    capped[valid] = gain > 1000/mx[valid]
    out = np.zeros((*use.shape,6))
    out[use] = np.column_stack((terms[:,-1],terms[:,2],original,peak,capped & (peak<250),capped))
    return out


def partition(left,right):
    state = 2*(left[:,3]>=250)+(right[:,3]>=250)
    err, high = (right[:,:2]-left[:,:2]).T

    def score(x):
        return float(np.quantile(abs(x),.95)) if len(x) else None

    def distribution(x):
        return np.quantile(x,[.05,.5,.95]).tolist() if len(x) else None

    groups = {}
    for j,name in enumerate(GROUPS):
        mask = state==j
        ends = np.vstack((left[mask],right[mask]))
        groups[name] = dict(pairs=int(mask.sum()),direct=score(err[mask]),
                            original=distribution(ends[:,2]),decoded=distribution(ends[:,3]),
                            cap=int(np.count_nonzero(left[mask,4]+right[mask,4])),
                            extended_cap=int(np.count_nonzero(left[mask,5]+right[mask,5])))
    return dict(groups=groups, direct=score(err),
                without_crossing=score(err-high*((state==1)|(state==2))),
                without_sustained=score(err-high*(state==3)))


def measure(light,codes,frames,truth):
    result = a.measure(light,codes,frames,truth,arms=ARMS)
    left,right = [],[]
    for i,(p,c,src,ref) in enumerate(zip(light,codes,frames,truth,strict=True)):
        use = a.primary(src,ref)
        log = np.log2(np.maximum(ref @ a.h.W,.005))
        data = endpoints(p,c,src,ref,use)
        if i:
            motion = use & last_use & (abs(log-last_log)>.10)
            left.append(last[motion])
            right.append(data[motion])
        last,last_use,last_log = data,use,log
    info = partition(np.concatenate(left),np.concatenate(right))
    n = sum(g["pairs"] for g in info["groups"].values())
    if (any(v["motion_pairs"]!=n for v in result.values()) or
            (n and abs(result["hard"]["motion"]-info["direct"])>1e-9)):
        raise ValueError("H14 motion reconstruction failed")
    return dict(result, attribution=info)


def verify(row,old):
    summary = {k:row[k] for k in ("clip","scene","look","n")}
    if row["n"]>=50:
        summary.update(pairs=row["hard"]["motion_pairs"],shipped=row["shipped"]["motion"],
                       hard=row["hard"]["motion"])
    b.historical(summary,old)
    if row["n"]>=50:
        row["drift"] = {k:summary[k+"_drift"] for k in ("shipped","hard")}


def report(rows):
    results = {}
    for look in a.LOOKS:
        group = [r for r in rows if r["look"]==look and r["n"]>=50]
        eligible = [r for r in group if r["hard"]["motion_pairs"]>=1000]
        item = {k:a.h9_report.check(group,k) for k in ARMS}
        for key in ("without_crossing","without_sustained"):
            item[key] = [r["clip"] for r in eligible if
                         r["attribution"][key]>r["shipped"]["motion"]+.02]
        item["pairs"] = {g:sum(r["attribution"]["groups"][g]["pairs"] for r in eligible)
                         for g in GROUPS}
        item["max_drift"] = {k:max(abs(r["drift"][k] or 0) for r in group)
                             for k in ("shipped","hard")}
        results[look] = item
    return results


def main(out):
    a.cv2.setNumThreads(1)
    if a.screen.digest(a.screen.b0.CLI)!=json.loads(a.REG.read_bytes())["cli_sha256"]:
        raise ValueError("Wrong native CLI")
    old = [json.loads(line) for line in b.BASE.read_text().splitlines()]
    a.summarize(old)
    out.mkdir()
    a.screen.dump(out/(a.screen.DEFAULT+".json"),dict(analytic=True,source_curve=a.screen.DEFAULT))
    jobs = list(enumerate(a.panel()))
    rows = []
    with (out/"rows.jsonl").open("x") as f, ThreadPoolExecutor(2) as pool:
        replay = (r for pair in pool.map(lambda job:a.run_scene(out,job,measure),jobs) for r in pair)
        for row,baseline in zip(replay,old,strict=True):
            verify(row,baseline)
            rows.append(row)
            print(json.dumps(row,allow_nan=False),file=f,flush=True)
            print(row["clip"],flush=True)
    a.screen.dump(out/"result.json",dict(registration=a.screen.digest(REG),baseline=a.screen.digest(b.BASE),
                  rows=a.screen.digest(out/"rows.jsonl"),results=report(rows)))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    main(parser.parse_args().out.resolve())
