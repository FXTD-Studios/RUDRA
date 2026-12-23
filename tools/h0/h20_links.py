"""H20 isolate frame-link disagreements. Uses reference light for gain."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0 import h19_runs as prior
from tools.h0.h19_runs import a, h17, load

REG = a.REG.with_name("h20_links_1_5.json")
BASE = prior.BASE.parent/"h19_runs"
ARMS = ("shared","decoded","intersection","union","luma")
GROUPS = ("neither","extra","missing_low_y","both","missing_high_y")


def link_sets(frames,codes,cuts=(0,)):
    original = prior.links(frames,2,cuts)
    decoded = prior.links(codes,514,cuts)
    # Use integer Y' coefficients to preserve equality at the threshold.
    y = codes.astype(np.int32) @ np.array([2126,7152,722],np.int32)
    luma = abs(np.diff(y,axis=0))<=5140000
    for i in cuts:
        if i:
            luma[i-1] = False
    return dict(shared=original,decoded=decoded,intersection=original&decoded,
                union=original|decoded,luma=luma)


def categories(links):
    state = 2*links["shared"]+links["decoded"]
    state[(state==2)&~links["luma"]] = 4
    return state


def partition(arrays,links,out,result):
    light,codes,frames,truth = arrays
    cfg = a.h.load_config(None)
    state = categories(links)
    counts = {k:np.zeros(len(GROUPS),np.int64) for k in ("all","clipped","high","motion")}
    counts["all"] = np.bincount(state.ravel(),minlength=len(GROUPS))
    edges = np.zeros_like(counts["all"])
    for i,(p,src,ref,image) in enumerate(zip(light,frames,truth,out,strict=True)):
        use = a.primary(src,ref)
        log = np.log2(np.maximum(ref @ a.h.W,.005))
        y = h17.qa._luminance_2020(image,"rec2020")
        if i:
            clipped = ((src.max(-1)>=cfg["band_lower_codes"]["clipped"]) &
                       (abs(src.astype(np.int16)-prev.astype(np.int16)).max(-1)<=cfg["still_codes_clipped"]) &
                       (y>0)&(py>0))
            motion = use & last_use & (abs(log-last_log)>.10)
            high = abs(np.log2(y[clipped])-np.log2(py[clipped]))>.10
            pair = state[i-1]
            for key,x in (("clipped",pair[clipped]),("high",pair[clipped][high]),("motion",pair[motion])):
                counts[key] += np.bincount(x,minlength=len(GROUPS))
            edges += np.bincount(pair[links["luma"][i-1]],minlength=len(GROUPS))
        prev,py,last_use,last_log = src,y,use,log
    if (counts["clipped"].sum()!=result["bands"]["clipped"]["pairs"] or
            counts["motion"].sum()!=result["motion_pairs"] or
            counts["clipped"][:2].sum()!=0 or counts["all"].sum()!=state.size):
        raise ValueError("Pair support changed")
    counts["luma_links"] = edges
    return {key:dict(zip(GROUPS,map(int,v),strict=True)) for key,v in counts.items()}


def evaluate(root,row,old):
    if any(row[k]!=old[k] for k in row):
        raise ValueError("Panel drift")
    if row["n"]<50:
        return row
    arrays = load(root/row["clip"]/"inputs",row["hashes"])
    links = link_sets(arrays[2],arrays[1])
    candidates = prior.render(*arrays,link_sets=links)
    result = a.measure(*arrays,arms=ARMS,candidates=candidates)
    for k in ("shipped","shared","decoded"):
        x,y = result[k],old[k]
        if (x["bands"]!=y["bands"] or x["motion_pairs"]!=y["motion_pairs"] or
                (x["motion_pairs"] and abs(x["motion"]-y["motion"])>1e-9)):
            raise ValueError((row["clip"],k,"control drift"))
    pairs = partition(arrays,links,candidates["decoded"],result["decoded"])
    return dict(row,**result,pairs=pairs)


def report(rows):
    if len(rows)!=50 or len({r["clip"] for r in rows})!=50:
        raise ValueError("Incomplete panel")
    results = {}
    for look in a.LOOKS:
        group = [r for r in rows if r["look"]==look and r["n"]>=50]
        results[look] = {k:a.h9_report.check(group,k) for k in ARMS}
    focus = [name for g in results.values() for name,test in g["decoded"]["checks"].items()
             if "worse clipped" in test["failed"]]
    if len(focus)!=11:
        raise ValueError("Changed H19 cohort")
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
        registration=a.screen.digest(REG),rows=a.screen.digest(out/"rows.jsonl"),**report(rows)))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    main(args.root,args.out)
