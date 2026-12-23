"""H22 fixed-link gain diagnosis on cached virtual pans."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0 import h21_switch as h21
from tools.h0.h21_switch import a, load, prior, QA

REG = a.REG.with_name("h22_gain_1_5.json")
BASE = h21.BASE.parent/"h21_switch"
ARMS = ("luma","half")


def attenuate(name,links,active,gain,cuts):
    if name=="luma":
        return gain
    boundary = active[1:] ^ active[:-1]
    for i in cuts:
        if i:
            boundary[i-1] = False
    selected = np.zeros_like(active)
    selected[1:] |= boundary & active[1:]
    selected[:-1] |= boundary & active[:-1]
    for i,m in enumerate(links):
        selected[i+1] |= selected[i] & m
    for i in range(len(links)-1,-1,-1):
        selected[i] |= selected[i+1] & links[i]
    return np.where(selected,np.sqrt(gain),gain)


def count(x):
    return int(np.count_nonzero(x))


def classify(ref,shipped,out):
    moving = abs(ref)>.10
    reverse = moving & (ref*out<0)
    before = moving & (ref*shipped<0)
    over = moving & ~reverse & (abs(out)-abs(ref)>.10)
    under = moving & ~reverse & (abs(ref)-abs(out)>.10)
    need,added = ref-shipped,out-shipped
    return dict(pairs=len(ref),moving=count(moving),reversal=count(reverse),
                new_reversal=count(reverse & ~before),fixed_reversal=count(before & ~reverse),
                overshoot=count(over),undershoot=count(under),
                within=count(moving & ~(reverse|over|under)),error=count(abs(out-ref)>.10),
                stable_error=count(~moving & (abs(out-ref)>.10)),
                opposing=count(added*need<0),past=count((added*need>0)&(abs(added)>abs(need))),
                partial=count((added*need>0)&(abs(added)<=abs(need))),
                zero=count((added==0)&(need!=0)),no_need=count(need==0))


def summarize(parts,old,arms=ARMS):
    data = {k:np.concatenate([p[k] for p in parts]) for k in parts[0]}
    switch = data["switch"]
    masks = dict(all=np.ones_like(switch),switch=switch,enter=switch & data["active"],
                 leave=switch & ~data["active"])
    result = {}
    for name,mask in masks.items():
        result[name] = {k:classify(data["ref"][mask],data["shipped"][mask],data[k][mask])
                        for k in ("shipped",*arms)}
    for name in ("all","switch"):
        stats = result[name]
        values = [v for k,v in old.items() if name=="all" or k.startswith("switch_")]
        for key,arm,metric in (("pairs","luma","pairs"),("error","luma","error"),
                               ("shipped_error","shipped","error")):
            if stats[arm][metric]!=sum(v[key] for v in values):
                raise ValueError((name,key,"H21 count mismatch"))
    return result


def diagnose(arrays,outputs,active,bright,old):
    light,_,frames,truth = arrays
    cfg = a.h.load_config(None)
    parts = {"clipped":[],"bright":[]}
    worst = 0.
    for i,src in enumerate(frames):
        images = dict(shipped=light[i],ref=truth[i],**{k:v[i] for k,v in outputs.items()})
        y = {k:QA._luminance_2020(v,"rec2020") for k,v in images.items()}
        if i:
            clipped = ((src.max(-1)>=cfg["band_lower_codes"]["clipped"]) &
                       (abs(src.astype(np.int16)-last.astype(np.int16)).max(-1)<=cfg["still_codes_clipped"]) &
                       (y["luma"]>0)&(py["luma"]>0))
            for name,mask in (("clipped",clipped),("bright",bright[i-1])):
                m = mask & (y["ref"]>0)&(py["ref"]>0)
                if any(np.any(y[k][m]<=0) or np.any(py[k][m]<=0) for k in y):
                    raise ValueError("Invalid output")
                now = {k:np.log2(v[m]).astype(float) for k,v in y.items()}
                then = {k:np.log2(v[m]).astype(float) for k,v in py.items()}
                changes = {k:now[k]-then[k] for k in y}
                for k in outputs:
                    gain_delta = (now[k]-now["shipped"])-(then[k]-then["shipped"])
                    diff = changes[k]-changes["shipped"]-gain_delta
                    if not np.isfinite(diff).all():
                        raise ValueError("Nonfinite changes")
                    worst = max(worst,float(np.max(abs(diff),initial=0)))
                parts[name].append(dict(changes,active=active[i][m],
                                        switch=active[i][m]^active[i-1][m]))
        last,py = src,y
    if worst>1e-9:
        raise ValueError("Reconstruction")
    return dict(max_delta=worst,**{k:summarize(v,old[k],tuple(outputs)) for k,v in parts.items()})


def evaluate(root,row,old):
    if any(row[k]!=old[k] for k in row):
        raise ValueError("Panel changed")
    if row["n"]<50:
        return row
    arrays = load(root/row["clip"]/"inputs",row["hashes"])
    _,codes,frames,_ = arrays
    luma = h21.prev.link_sets(frames,codes)["luma"]
    _,bright = h21.probe(codes,luma)
    active = {}
    outputs = prior.render(*arrays,link_sets={k:luma for k in ARMS},activity=active,gain_rule=attenuate)
    if not np.array_equal(active["luma"],active["half"]):
        raise ValueError("Eligibility changed")
    result = a.measure(*arrays,arms=ARMS,candidates=outputs)
    for k in ("shipped","luma"):
        x,y = result[k],old[k]
        if (x["bands"]!=y["bands"] or x["motion_pairs"]!=y["motion_pairs"] or
                (x["motion_pairs"] and abs(x["motion"]-y["motion"])>1e-9)):
            raise ValueError((row["clip"],k,"control drift"))
    info = diagnose(arrays,outputs,active["luma"],bright,old["diagnosis"])
    return dict(row,**result,diagnosis=info)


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
    improved = all(t["all"]["half"]["error"]<t["all"]["luma"]["error"] for t in totals.values())
    return dict(results=results,focus=meta["focus"],totals=totals,improved_both=improved,
                passed=improved and all(g["half"]["passed"] for g in results.values()))


def main(root,out):
    a.cv2.setNumThreads(1)
    meta = json.loads((BASE/"result.json").read_bytes())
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
    a.screen.dump(out/"result.json",dict(manifest=meta["manifest"],baseline=meta["rows"],
        registration=a.screen.digest(REG),rows=a.screen.digest(out/"rows.jsonl"),**report(rows,meta)))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    main(args.root,args.out)
