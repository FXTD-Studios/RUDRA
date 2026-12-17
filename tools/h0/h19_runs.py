"""H19 offline, full-shot eligibility and gain feasibility on cached H18 inputs."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0.h18_cache import a, load, h17
from tools.h0.h18_report import focus

REG = a.REG.with_name("h19_runs_1_5.json")
BASE = a.prev.ROOT/"reports/h0/h18_paired"
ARMS = ("run","shared","decoded")


def links(samples,tolerance,cuts):
    connected = np.max(abs(np.diff(samples.astype(np.int32),axis=0)),axis=-1)<=tolerance
    for i in cuts:
        if not 0<=i<len(samples):
            raise ValueError("Cut outside shot")
        if i:
            connected[i-1] = False
    return connected


def runs(connected,valid,ev,limit):
    """Accumulate each run forward, then broadcast the last state backward."""
    enabled = valid.copy()
    total = ev.copy()
    count = np.ones_like(ev,dtype=np.int32)
    bound = limit.copy()
    for i,m in enumerate(connected,1):
        enabled[i] &= ~m | enabled[i-1]
        total[i] += np.where(m,total[i-1],0.)
        count[i] += np.where(m,count[i-1],0)
        bound[i] = np.where(m,np.minimum(bound[i],bound[i-1]),bound[i])
    gain = np.minimum(np.exp2(total/count),bound)
    for i in range(len(connected)-1,-1,-1):
        m = connected[i]
        enabled[i] = np.where(m,enabled[i+1],enabled[i])
        gain[i] = np.where(m,gain[i+1],gain[i])
    return enabled,gain


def render(light,codes,frames,truth,cuts=(0,),*,link_sets=None,activity=None,gain_rule=None):
    original,decoded = frames.max(-1),codes.max(-1)/257.
    y,mx = light @ a.h.W,light.max(-1)
    valid = (original>165)&(decoded>165)&((decoded<250)|(original<250))&(y>0)&(mx<=1000)
    ev = np.zeros_like(y,dtype=float)
    ev[valid] = np.log2(np.clip((truth @ a.h.W)[valid]/y[valid],.25,4.))
    limit = np.ones_like(ev)
    limit[valid] = 1000/mx[valid]
    candidates = {}

    def apply(name,active,gain):
        if np.any(active & ~valid):
            raise ValueError("Protected sample")
        out = light.copy()
        p = light[active]
        scaled = p*gain[active,None]
        if np.any(scaled>1000+1e-9):
            raise ValueError("Peak before rounding")
        out[active] = a.h.requantize(p,scaled)
        if not np.isfinite(out).all() or np.any(out[active]>a.h.LIMIT):
            raise ValueError("Invalid rounded output")
        candidates[name] = out
        if activity is not None:
            activity[name] = active

    if link_sets is not None:
        for name,connected in link_sets.items():
            if connected.shape!=valid[1:].shape or connected.dtype!=np.bool_:
                raise ValueError("Invalid links")
            if any(i and np.any(connected[i-1]) for i in cuts):
                raise ValueError("Link spans cut")
            active,gain = runs(connected,valid,ev,limit)
            if gain_rule is not None:
                gain = gain_rule(name,connected,active,gain,cuts)
            apply(name,active,gain)
        return candidates

    enabled,gain = runs(links(frames,2,cuts),valid,ev,limit)
    apply("run",enabled,np.minimum(np.exp2(ev),limit))
    apply("shared",enabled,gain)
    apply("decoded",*runs(links(codes,514,cuts),valid,ev,limit))
    return candidates


def excess(arrays,candidates):
    light,codes,frames,truth = arrays
    cfg = a.h.load_config(None)
    counts = {k:0 for k in candidates}
    stable = 0
    for i,(p,c,src,ref) in enumerate(zip(*arrays,strict=True)):
        y,_ = h17.frame(p,c,src,ref)
        for k,out in candidates.items():
            y[k] = h17.qa._luminance_2020(out[i],"rec2020")
        if i:
            m = dict(h17.masks(src,prev,y,py,cfg))["clipped"]
            m &= (y["reference"]>0)&(py["reference"]>0)
            def delta(k):
                if np.any(y[k][m]<=0) or np.any(py[k][m]<=0):
                    raise ValueError("Support loss")
                return (np.log2(y[k][m])-np.log2(py[k][m])).astype(float)
            d = delta("reference")
            still = abs(d)<=.10
            stable += int(still.sum())
            for k in candidates:
                counts[k] += int((still & (abs(delta(k)-d)>.10)).sum())
        prev,py = src,y
    return dict(stable=stable,**counts)


def evaluate(root,row,old):
    if any(row[k]!=old[k] for k in row):
        raise ValueError("Manifest changed")
    if row["n"]<50:
        return row
    arrays = load(root/row["clip"]/"inputs",row["hashes"])
    candidates = render(*arrays)
    result = a.measure(*arrays,arms=("extended",*ARMS),candidates=candidates)
    for k in ("shipped","extended"):
        x,y = result[k],old["control"][k]
        if (x["bands"]!=y["bands"] or x["motion_pairs"]!=y["motion_pairs"] or
                (x["motion_pairs"] and abs(x["motion"]-y["motion"])>1e-9)):
            raise ValueError((row["clip"],k,"control drift"))
    if focus(old["control"],"clipped"):
        g = old["bands"]["clipped"]
        candidates["extended"] = np.stack([a.oracle(p,t,s,c,False,extend=True)
                                           for p,c,s,t in zip(*arrays,strict=True)])
        values = excess(arrays,candidates)
        if values["stable"]!=g["valid"]-g["moving"] or values["extended"]!=g["extended"]["excess"]:
            raise ValueError("Changed H17 support or excess")
        result["excess"] = values
    return dict(row,**result)


def main(root,out):
    a.cv2.setNumThreads(1)
    meta = json.loads((BASE/"verified.json").read_bytes())
    for key,path in (("manifest",root/"manifest.json"),("rows",BASE/"rows.jsonl")):
        if a.screen.digest(path)!=meta[key]:
            raise ValueError(key)
    inputs = json.loads((root/"manifest.json").read_bytes())["rows"]
    old = list(map(json.loads,(BASE/"rows.jsonl").read_text().splitlines()))
    out.mkdir()
    rows = []
    with (out/"rows.jsonl").open("x") as f, ThreadPoolExecutor(2) as pool:
        for row in pool.map(lambda pair:evaluate(root,*pair),zip(inputs,old,strict=True)):
            rows.append(row)
            print(json.dumps(row,allow_nan=False),file=f,flush=True)
            print(row["clip"],flush=True)
    if len(rows)!=50 or sum("excess" in r for r in rows)!=5:
        raise ValueError("Incomplete panel")
    results = {}
    for look in a.LOOKS:
        group = [r for r in rows if r["look"]==look and r["n"]>=50]
        results[look] = {k:a.h9_report.check(group,k) for k in ("extended",*ARMS)}
    a.screen.dump(out/"result.json",dict(manifest=meta["manifest"],baseline=meta["rows"],
        registration=a.screen.digest(REG),rows=a.screen.digest(out/"rows.jsonl"),results=results))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    main(args.root,args.out)
