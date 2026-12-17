"""H18 same-cache comparison and pair-local arithmetic diagnostics."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0.h18_cache import a, h16, h17, load, REG

qa = h17.qa
CASES = ("extended","switch_off","cap_restored","both")
GROUPS = ("neither","cap_only","switch_only","joint")


def lost_gain(p,ref,capped):
    lost = np.zeros_like(capped,dtype=float)
    y = p[capped] @ a.h.W
    gain = np.exp2(np.log2(np.clip((ref[capped] @ a.h.W)/y,.25,4.)))
    lost[capped] = np.log2(gain*p[capped].max(-1)/1000)
    return lost


def interventions(parts,cfg,info):
    x = {k:np.concatenate([part[k] for part in parts]) for k in
         ("extended","shipped","valid","reference","extended_switch","extended_cap","restore")}
    mask = x["valid"]
    ref = x["reference"].astype(float)
    limit = cfg["flicker_still_p95_max_stops"]
    stable = abs(ref)<=limit
    def stats(v):
        hist = qa._Hist()
        hist.add(abs(v))
        return a.h.stats(hist,cfg)
    switch = x["extended_switch"]
    groups = 2*switch+x["extended_cap"]
    result = {}
    for case in CASES:
        change = x["extended"].astype(float)
        if case in ("cap_restored","both"):
            change += x["restore"]
        if case in ("switch_off","both"):
            change[switch] = x["shipped"][switch]
        residual = change[mask]-ref
        excess = stable & (abs(residual)>limit)
        gate = stats(x["extended"] if case=="extended" else change)
        result[case] = dict(gate=gate,residual_p95=stats(residual)["p95"],
                            excess=int(excess.sum()),partition={g:int((excess & (groups[mask]==i)).sum())
                            for i,g in enumerate(GROUPS)})
    if any(result["extended"][k]!=info["extended"][k] for k in ("excess","gate","residual_p95")):
        raise ValueError("H17 reconstruction")
    return result


def paired(arrays):
    cfg = a.h.load_config(None)
    parts = {k:[] for k in qa.BANDS}
    for i,(p,c,src,ref) in enumerate(zip(*arrays,strict=True)):
        y,state = h17.frame(p,c,src,ref)
        lost = lost_gain(p,ref,state["extended"][1])
        if i:
            h17.collect(src,prev,y,py,state,last,cfg,parts)
            for band,m in h17.masks(src,prev,y,py,cfg):
                item = parts[band][-1]
                item["restore"] = lost[m]-prior[m]
                item["extended_switch"] = state["extended"][0][m]^last["extended"][0][m]
                item["extended_cap"] = state["extended"][1][m]|last["extended"][1][m]
        prev,py,last,prior = src,y,state,lost
    result = {}
    for band,items in parts.items():
        subset = [dict(t,extended_switch=t["extended_switch"][t["valid"]],
                       extended_cap=t["extended_cap"][t["valid"]]) for t in items]
        summary = h17.summarize(subset,cfg)
        summary["cases"] = interventions(items,cfg,summary)
        result[band] = summary
    return result


def evaluate(root,row,old):
    if any(row[k]!=old[k] for k in ("scene","look","n","clip")):
        raise ValueError("Identity mismatch")
    if row["n"]<50:
        return row
    arrays = load(root/row["clip"]/"inputs",row["hashes"])
    if int(a.primary(arrays[2][4],arrays[3][4]).sum())!=row["n"]:
        raise ValueError("Primary support")
    control = h16.measure(*arrays)
    bands = paired(arrays)
    drift = []
    for band,info in bands.items():
        for arm in h17.ARMS:
            g = info[arm]["gate"]
            if g!=control[arm]["bands"][band]:
                raise ValueError((row["clip"],band,arm,"H16/H17 mismatch"))
            archived = old[arm]["bands"][band]
            if g!=archived:
                drift.append(dict(band=band,arm=arm,archived=archived,current=g))
    return dict(row,bands=bands,drift=drift,control=control)


def main(root,out):
    a.cv2.setNumThreads(1)
    path = root/"manifest.json"
    meta = json.loads(path.read_bytes())
    if meta["registration"]!=a.screen.digest(REG) or meta["baseline"]!=a.screen.digest(h17.BASE):
        raise ValueError("Changed inputs")
    old = list(map(json.loads,h17.BASE.read_text().splitlines()))
    if len(meta["rows"])!=50 or len(old)!=50:
        raise ValueError("Incomplete panel")
    out.mkdir()
    rows = []
    with (out/"rows.jsonl").open("x") as f, ThreadPoolExecutor(2) as pool:
        for r in pool.map(lambda pair:evaluate(root,*pair),zip(meta["rows"],old,strict=True)):
            rows.append(r)
            print(json.dumps(r,allow_nan=False),file=f,flush=True)
            print(r["clip"],flush=True)
    controls = [dict(r,**r.get("control",{})) for r in rows]
    results = {}
    for look in a.LOOKS:
        group = [r for r in controls if r["look"]==look and r["n"]>=50]
        results[look] = {arm:a.h9_report.check(group,arm) for arm in h16.ARMS}
    a.screen.dump(out/"verified.json",dict(manifest=a.screen.digest(path),rows=a.screen.digest(out/"rows.jsonl"),
                  registration=meta["registration"],baseline=meta["baseline"],results=results))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    main(args.root,args.out)
