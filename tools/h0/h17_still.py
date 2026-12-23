"""H17 paired reference changes on H16 stillness masks. Development only."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from rudra.qa import hdr_qa as qa
from tools.h0.h16_boundary import a

REG = a.REG.with_name("h17_still_1_5.json")
BASE = a.prev.ROOT/"reports/h0/h16_boundary/rows.jsonl"
ARMS = ("shipped","hard","extended")
FLAGS = ("original_low","decoded_low","original_high","decoded_high","switch","cap")


def frame(p,c,src,ref):
    original, decoded = src.max(-1),c.max(-1)/257.
    y, mx = p @ a.h.W, p.max(-1)
    valid = (original>165)&(decoded>165)&(y>0)&(mx<=1000)
    capped = np.zeros_like(valid)
    gain = np.exp2(np.log2(np.clip((ref[valid] @ a.h.W)/y[valid],.25,4.)))
    capped[valid] = gain>1000/mx[valid]
    state = dict(original_low=original<=165,decoded_low=decoded<=165,
                 original_high=original>=250,decoded_high=decoded>=250)
    values = {"reference":qa._luminance_2020(ref,"rec2020")}
    for arm in ARMS:
        extended = arm=="extended"
        out = p if arm=="shipped" else a.oracle(p,ref,src,c,False,extend=extended)
        values[arm] = qa._luminance_2020(out,"rec2020")
        active = valid & ((decoded<250) | (extended & (original<250))) & (arm!="shipped")
        state[arm] = active,active & capped
    return values,state


def masks(src,prev,y,py,cfg):
    if src.shape[1]>cfg["temporal_analysis_width"]:
        raise ValueError("H17 requires full-size analysis")
    top = src.max(-1)
    move = abs(src.astype(np.int16)-prev.astype(np.int16)).max(-1)
    lo = cfg["band_lower_codes"]
    for band,upper in zip(qa.BANDS,(*qa.BANDS[1:],None),strict=True):
        limit = cfg["still_codes_clipped" if band=="clipped" else "still_codes_other"]
        use = (move<=limit)&(top>=lo[band])&(top<(lo[upper] if upper else 256))
        pos = {k:(y[k]>0)&(py[k]>0) for k in ARMS}
        if any(np.any(use & (v!=pos["shipped"])) for v in pos.values()):
            raise ValueError("Different output support")
        yield band,use & pos["shipped"]


def collect(src,prev,y,py,state,last,cfg,parts):
    for band,m in masks(src,prev,y,py,cfg):
        valid = (y["reference"][m]>0)&(py["reference"][m]>0)
        changes = {}
        for k,v in y.items():
            if k=="reference":
                changes[k] = np.log2(v[m][valid])-np.log2(py[k][m][valid])
            else:
                changes[k] = np.log2(v[m])-np.log2(py[k][m])
        flags = {k:(state[k][m]^last[k][m])[valid] for k in FLAGS[:4]}
        for arm in ARMS:
            flags[arm+"_switch"] = (state[arm][0][m]^last[arm][0][m])[valid]
            flags[arm+"_cap"] = (state[arm][1][m]|last[arm][1][m])[valid]
        parts[band].append(dict(changes,valid=valid,**flags))


def summarize(parts,cfg):
    x = {k:np.concatenate([p[k] for p in parts]) for k in parts[0]}
    def stats(v):
        hist = qa._Hist()
        hist.add(abs(v))
        return a.h.stats(hist,cfg)
    ref = x["reference"].astype(float)
    limit = cfg["flicker_still_p95_max_stops"]
    moving = abs(ref)>limit
    info = dict(reference_p95=stats(ref)["p95"],valid=len(ref),moving=int(moving.sum()),
                invalid=int((~x["valid"]).sum()))
    for arm in ARMS:
        d = x[arm][x["valid"]].astype(float)
        err = d-ref
        high, off = abs(d)>limit,abs(err)>limit
        excess = off & ~moving
        flags = {k:x[k if k in FLAGS[:4] else arm+"_"+k] for k in FLAGS}
        info[arm] = dict(gate=stats(x[arm]),residual_p95=stats(err)["p95"],
                         bias=float(err.mean()) if len(err) else None,
                         residual_high=int(off.sum()),excess=int(excess.sum()),
                         output_high=int(high.sum()),output_moving=int((high&moving).sum()),
                         output_off=int((high&off).sum()),output_both=int((high&moving&off).sum()),
                         overlap={k:int(v.sum()) for k,v in flags.items()},
                         excess_overlap={k:int((v&excess).sum()) for k,v in flags.items()})
    return info


def measure(light,codes,frames,truth):
    cfg = a.h.load_config(None)
    parts = {k:[] for k in qa.BANDS}
    for i,(p,c,src,ref) in enumerate(zip(light,codes,frames,truth,strict=True)):
        y,state = frame(p,c,src,ref)
        if i:
            collect(src,prev,y,py,state,last,cfg,parts)
        prev,py,last = src,y,state
    return dict(bands={k:summarize(v,cfg) for k,v in parts.items()})


def verify(row,old):
    for k in ("clip","scene","look","n"):
        if row[k]!=old[k]:
            raise ValueError(k)
    if row["n"]<50:
        return
    for band in qa.BANDS:
        info = row["bands"][band]
        for arm in ARMS:
            g = info[arm]["gate"]
            original = old[arm]["bands"][band]
            if g["pairs"]!=original["pairs"] or g["result"]!=original["result"]:
                raise ValueError((row["clip"],band,arm,g,original))
            info[arm]["drift"] = g["p95"]-original["p95"] if g["pairs"] else None


def main(out):
    a.cv2.setNumThreads(1)
    if a.screen.digest(a.screen.b0.CLI)!=json.loads(a.REG.read_bytes())["cli_sha256"]:
        raise ValueError("Wrong native CLI")
    if a.screen.digest(BASE)!=json.loads(BASE.with_name("result.json").read_bytes())["rows"]:
        raise ValueError("Changed H16 rows")
    old = [json.loads(line) for line in BASE.read_text().splitlines()]
    if len(old)!=50 or len({r["clip"] for r in old})!=50:
        raise ValueError("Incomplete panel")
    out.mkdir()
    a.screen.dump(out/(a.screen.DEFAULT+".json"),dict(analytic=True,source_curve=a.screen.DEFAULT))
    jobs = list(enumerate(a.panel()))
    with (out/"raw.jsonl").open("x") as raw, ThreadPoolExecutor(2) as pool:
        replay = (r for pair in pool.map(lambda job:a.run_scene(out,job,measure),jobs) for r in pair)
        for row in replay:
            print(json.dumps(row,allow_nan=False),file=raw,flush=True)
            print(row["clip"],flush=True)
    with (out/"rows.jsonl").open("x") as f:
        for line,baseline in zip((out/"raw.jsonl").read_text().splitlines(),old,strict=True):
            row = json.loads(line)
            verify(row,baseline)
            print(json.dumps(row,allow_nan=False),file=f)
    a.screen.dump(out/"verified.json",dict(registration=a.screen.digest(REG),baseline=a.screen.digest(BASE),
                  rows=a.screen.digest(out/"rows.jsonl")))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    main(parser.parse_args().out.resolve())
