"""H21: explain broken decoded-luma links and test fixed neighbour support."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0 import h20_links as prev
from tools.h0.h20_links import a, h17, load, prior

BASE = prev.BASE.parent/"h20_links"
REG = a.REG.with_name("h21_switch_1_5.json")
ARMS = ("luma","local")
QA = h17.qa


def probe(codes,linked,cuts=(0,)):
    peak = codes.max(-1)>=240*257
    bright = ~linked & peak[:-1] & peak[1:]
    result = linked.copy()
    kernel = np.ones((3,3),np.uint8)
    kernel[1,1] = 0
    for i,m in enumerate(linked):
        if i+1 in cuts:
            bright[i] = False
            result[i] = False
            continue
        n = a.cv2.filter2D(m.astype(np.uint8),-1,kernel,borderType=a.cv2.BORDER_CONSTANT)
        result[i] |= bright[i] & (n>=5)
    return result,bright


def classify(changes,broken,switch,selected):
    ref = changes["ref"]
    moving = abs(ref)>.10
    high = abs(changes["luma"])>.10
    err = abs(changes["luma"].astype(float)-ref)>.10
    base = abs(changes["shipped"].astype(float)-ref)>.10
    local = abs(changes["local"].astype(float)-ref)>.10
    state = 4*broken.astype(int)+2*switch+moving
    if np.any(switch & ~broken) or np.any(selected & ~broken):
        raise ValueError("Inconsistent linked state")
    masks = dict(pairs=np.ones_like(moving),output_high=high,error=err,shipped_error=base,
                 new_error=err & ~base,local_error=local,selected=selected,
                 selected_error=selected & err,high_error=high & err)
    counts = {k:np.bincount(state[m],minlength=8) for k,m in masks.items()}
    return {name:{k:int(v[i]) for k,v in counts.items()} for i,name in enumerate(
        ("linked_stable","linked_moving","invalid_stable","invalid_moving",
         "broken_stable","broken_moving","switch_stable","switch_moving")) if i not in (2,3)}


def diagnose(arrays,outputs,active,links,bright,old):
    light,_,frames,truth = arrays
    cfg = a.h.load_config(None)
    data = {"clipped":[],"bright":[]}
    gate,off = QA._Hist(),QA._Hist()
    invalid = missing = 0
    for i,src in enumerate(frames):
        images = dict(shipped=light[i],ref=truth[i],**{k:v[i] for k,v in outputs.items()})
        y = {k:QA._luminance_2020(v,"rec2020") for k,v in images.items()}
        if i:
            clipped = ((src.max(-1)>=cfg["band_lower_codes"]["clipped"]) &
                       (abs(src.astype(np.int16)-last.astype(np.int16)).max(-1)<=cfg["still_codes_clipped"]) &
                       (y["luma"]>0)&(py["luma"]>0))
            broken = ~links["luma"][i-1]
            switch = active[i]^active[i-1]
            selected = broken & links["local"][i-1]
            missing += int((clipped & broken).sum())
            for name,m in (("clipped",clipped),("bright",bright[i-1])):
                valid = (y["ref"][m]>0)&(py["ref"][m]>0)
                if name=="clipped":
                    invalid += int((~valid).sum())
                changes,full = {},{}
                for k in y:
                    if k=="ref":
                        changes[k] = np.log2(y[k][m][valid])-np.log2(py[k][m][valid])
                    else:
                        if np.any(y[k][m]<=0) or np.any(py[k][m]<=0):
                            raise ValueError("Nonpositive output")
                        d = np.log2(y[k][m])-np.log2(py[k][m])
                        changes[k] = d[valid]
                        full[k] = d
                if name=="clipped":
                    gate.add(abs(full["luma"]))
                    off.add(abs(np.where(switch[m],full["shipped"],full["luma"])))
                data[name].append(dict(changes,broken=broken[m][valid],switch=switch[m][valid],
                                       selected=selected[m][valid]))
        last,py = src,y
    if (a.h.stats(gate,cfg)!=old["luma"]["bands"]["clipped"] or
            missing!=old["pairs"]["clipped"]["missing_high_y"]):
        raise ValueError("Clipped reconstruction")
    info = dict(invalid=invalid,without_switch=a.h.stats(off,cfg))
    for name,parts in data.items():
        x = {k:np.concatenate([p[k] for p in parts]) for k in parts[0]}
        info[name] = classify({k:x[k] for k in y},x["broken"],x["switch"],x["selected"])
    return info


def evaluate(root,row,old):
    if any(row[k]!=old[k] for k in row):
        raise ValueError("Input identity")
    if row["n"]<50:
        return row
    arrays = load(root/row["clip"]/"inputs",row["hashes"])
    _,codes,frames,_ = arrays
    luma = prev.link_sets(frames,codes)["luma"]
    local,bright = probe(codes,luma)
    links = dict(luma=luma,local=local)
    activity = {}
    outputs = prior.render(*arrays,link_sets=links,activity=activity)
    result = a.measure(*arrays,arms=ARMS,candidates=outputs)
    for k in ("shipped","luma"):
        x,y = result[k],old[k]
        if (x["bands"]!=y["bands"] or x["motion_pairs"]!=y["motion_pairs"] or
                (x["motion_pairs"] and abs(x["motion"]-y["motion"])>1e-9)):
            raise ValueError((row["clip"],k,"control drift"))
    info = diagnose(arrays,outputs,activity["luma"],links,bright,old)
    return dict(row,**result,diagnosis=info)


def report(rows,meta):
    if len(rows)!=50 or len({r["clip"] for r in rows})!=50:
        raise ValueError("Incomplete views")
    focus = [k for g in meta["results"].values() for k,v in g["luma"]["checks"].items()
             if "worse clipped" in v["failed"]]
    if len(focus)!=5:
        raise ValueError("Changed focus")
    results = {}
    for look in a.LOOKS:
        group = [r for r in rows if r["look"]==look and r["n"]>=50]
        results[look] = {k:a.h9_report.check(group,k) for k in ARMS}
    return dict(results=results,focus=focus)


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
