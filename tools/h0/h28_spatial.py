"""H28 decoded spatial weighting of H25 propagation. Reference-assisted research."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0 import h26_range as panel
from tools.h0.h26_range import a, count, h21, h22, h23, prior, prev

REG = a.REG.with_name("h28_spatial_1_5.json")
ARMS = ("luma","coordinated","uniform","smooth","edge")


def support(codes,cuts=(0,)):
    """Use only decoded codes. Average per-frame support once per linked run."""
    y = codes.astype(np.int32) @ np.array([2126,7152,722],np.int32)
    links = abs(np.diff(y,axis=0))<=5140000
    for i in cuts:
        if not 0<=i<len(y):
            raise ValueError("Cut outside shot")
        if i:
            links[i-1] = False
    close = np.zeros(y.shape,np.uint8)
    available = np.zeros(y.shape[1:],np.uint8)
    for axis in (1,2):
        match = abs(np.diff(y,axis=axis))<=5140000
        for end in (slice(1,None),slice(None,-1)):
            np.swapaxes(close,axis,1)[:,end] += match if axis==1 else match.swapaxes(1,2)
            np.swapaxes(available,axis-1,0)[end] += 1
    total = np.divide(close,available,out=np.full(y.shape,.5),where=available>0)
    n = np.ones_like(total,dtype=np.int32)
    for i,m in enumerate(links):
        total[i+1] += np.where(m,total[i],0.)
        n[i+1] += np.where(m,n[i],0)
    weight = total/n
    for i in range(len(links)-1,-1,-1):
        weight[i] = np.where(links[i],weight[i+1],weight[i])
    return weight,links


def blend(full,independent,weight):
    ev = np.log2(full)
    return np.where(full==independent,full,np.exp2(ev+weight*(np.log2(independent)-ev)))


def render(arrays,cuts=(0,)):
    light,codes,_,_ = arrays
    fraction,links = support(codes,cuts)
    activity,stats,gains = {},{},{}
    def rule(name,connected,enabled,gain,edges):
        if name=="luma":
            return gain
        if not gains:
            gains["coordinated"],_ = prev.coordinate(light,connected,enabled,gain,edges)
            gains["independent"],_ = h23.project(h23.log_y(light),connected,enabled,gain,edges)
        if name=="coordinated":
            return gains[name]
        w = .25 if name=="uniform" else .5*(fraction if name=="smooth" else 1.-fraction)
        value = blend(gains["coordinated"],gains["independent"],w)
        if np.any(connected & enabled[:-1] & (abs(np.diff(value,axis=0))>1e-9)):
            raise ValueError("Linked gains differ")
        return value
    outputs = prior.render(*arrays,cuts=cuts,link_sets={k:links for k in ARMS},
                           activity=activity,gain_rule=rule)
    enabled = activity["coordinated"]
    for k in ARMS[1:]:
        if not np.array_equal(enabled,activity[k]):
            raise ValueError("Eligibility drift")
        revert = h23.enforce(light,outputs[k],links,enabled,cuts)
        stats[k] = count(revert[0])+count(revert[1:] & ~links)
    return outputs,enabled,stats


def main(root,out):
    a.cv2.setNumThreads(1)
    meta,manifest,old = panel.inputs(root)
    source = h22.BASE/"rows.jsonl"
    if a.screen.digest(source)!=json.loads((h22.BASE/"result.json").read_bytes())["rows"]:
        raise ValueError("Changed H21 rows")
    historical = list(map(json.loads,source.read_text().splitlines()))
    out.mkdir()
    rows = []
    def run(job):
        return panel.evaluate(root,*job,renderer=render,arms=ARMS)
    with (out/"rows.jsonl").open("x") as f, ThreadPoolExecutor(2) as pool:
        for row in pool.map(run,zip(manifest,old,historical,strict=True)):
            rows.append(row)
            print(json.dumps(row,allow_nan=False),file=f,flush=True)
            print(row["clip"],flush=True)
    a.screen.dump(out/"result.json",dict(manifest=meta["manifest"],baseline=meta["rows"],
        registration=a.screen.digest(REG),rows=a.screen.digest(out/"rows.jsonl"),
        **panel.report(rows,meta,arms=ARMS)))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    main(args.root,args.out)
