"""H10 controls on the pinned H9 development panel. Run with OCIO 2.6."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np

from tools.h0 import h9_aces as h

ROOT = h.sc.REPO
REG = ROOT/"configs/experiments/h10_aces_controls_1_5.json"
ARMS = ("exposure", "grade", "continuous")


def prior():
    data = (ROOT/"reports/h0/h9_aces.jsonl").read_bytes()
    if hashlib.sha256(data).hexdigest() != json.loads(REG.read_bytes())["h9_sha256"]:
        raise ValueError("H9 evidence changed")
    return {r["clip"]:r for r in map(json.loads,data.splitlines())}


def smooth(t):
    t = np.clip(t,0.,1.)
    return t*t*(3-2*t)


def weight(codes):
    peak = codes.max(-1)/257.
    luma = (codes @ h.sc.W709)/257.
    return smooth((peak-165)/55)*smooth((luma-167)/28)*smooth((250-peak)/20)


def continuous(rgb,codes,table):
    w = weight(codes)
    peak = rgb.max(-1)
    use = (w>0) & (peak>0) & (peak<=1000)
    x = rgb[use]
    estimate = table[np.arange(3),codes[use]] @ h.sc.W709 * 203
    ev = np.log2(np.clip(estimate/(x @ h.W),.25,4.))
    gain = np.minimum(np.exp2(ev*w[use]),1000/peak[use])
    out = rgb.copy()
    out[use] = h.requantize(x,x*gain[:,None])
    if np.any(out[use] > h.LIMIT):
        raise ValueError("New excursion")
    return out


def crosses(a,b):
    return ((a>165*257) != (b>165*257)) | ((a>=250*257) != (b>=250*257))


def subset(x):
    return dict(n=len(x),tail=int((x>.10).sum()),p95=float(np.quantile(x,.95)) if len(x)>=1000 else None)


def tables(recipe):
    return {k:h.inverse(r) for k,r in (("exposure",dict(recipe,grade=None)),
                                        ("grade",dict(recipe,render_ev=0.)),
                                        ("metadata",recipe))}


def measure(job,previous):
    info,row,_ = job
    name = info["clip"]
    old = previous[name]
    storage = h.hdr_io.HDRStorage.from_dict(json.loads((h.MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    movie = h.FOLDER/(name+".shipped.mkv")
    meta = json.loads(movie.with_suffix(".part.mkv.json").read_bytes())
    cuts = meta["scene_cuts"]
    if cuts != old["cuts"] or meta["source_curve"] != "bt1886_shoulder" or meta["mastering_peak_nits"]!=1000:
        raise ValueError("Render drift")
    light = h.master.decode_master(movie,1280,720)
    codes = h.decoded(h.FOLDER/(name+".sdr.mkv"),(9,720,1280,3))
    cfg = h.load_config(None)
    meters = {k:h.QaMeter(h.Encoding("rec2020",1.,"display"),cfg,None,cuts) for k in ("shipped",*ARMS)}
    result = {k:dict(changed=0,original_low=0) for k in meters}
    errors = {k:[] for k in (*meters,"metadata")}
    last = {}
    split = []
    for i,(p,c) in enumerate(zip(light,codes,strict=True)):
        src,ref,md = h.read_pair(row,i,storage)
        if i==0:
            recipe = md["sdr_render"]
            lut = tables(recipe)
        if (md["sdr_render"]!=recipe or recipe["path"]!=info["look"] or
                md["pose"]["ev"]!=0 or md["clipped_fraction"]):
            raise ValueError("Unexpected recipe")
        use = h.primary(src,ref)
        low = src.max(-1)<=165
        log = np.log2(np.maximum(ref @ h.W,.005))
        peak = c.max(-1)
        motion = None
        if i and i not in cuts:
            motion = use & last_use & (abs(log-last_log)>.10)
            split.append(crosses(peak[motion],last_peak[motion]))
        for k in errors:
            if k=="shipped":
                out = p
            elif k=="continuous":
                out = continuous(p,c,lut["metadata"])
            else:
                out = h.adjust(p,c,lut[k])
            err = np.log2(np.maximum(out @ h.W,.005))-log
            if motion is not None:
                errors[k].append(abs(err[motion]-last[k][motion]))
            last[k] = err
            if k=="metadata":
                continue
            meters[k].add(out.astype(np.float32),frame_number=i,source_codes=src)
            a = result[k]
            changed = np.any(p!=out,axis=-1)
            a["changed"] += int(changed.sum())
            a["original_low"] += int((low & changed).sum())
            if i==4:
                a["picture"] = h.picture(out[None],ref[None],src[None])
                if a["picture"]["primary"]["pixels"]!=info["n"]:
                    raise ValueError("Changed support")
                a["active"] = int((changed & use).sum())
        last_use,last_log,last_peak = use,log,peak
    crossing = np.concatenate(split)
    partition = {}
    for k,v in errors.items():
        x = np.concatenate(v)
        q = float(np.quantile(x,.95)) if x.size else None
        if k in ("shipped","metadata"):
            original = old[k]["motion"]
            if len(x)!=old[k]["motion_pairs"] or (q!=original and (None in (q,original) or abs(q-original)>1e-8)):
                raise ValueError("Motion mismatch "+name)
        if k in ("metadata","continuous","shipped"):
            partition[k] = dict(crossing=subset(x[crossing]),other=subset(x[~crossing]))
        if k in meters:
            result[k].update(motion=q,motion_pairs=len(x),
                             bands={b:h.stats(hist,cfg) for b,hist in meters[k].bands.items()})
    if result["shipped"] != old["shipped"]:
        raise ValueError("H9 baseline mismatch "+name)
    if not recipe.get("grade") and (result["exposure"]!=old["metadata"] or result["grade"]!=old["version"]):
        raise ValueError("Null grade control failed "+name)
    print(name,"verified",flush=True)
    return dict(**info,**result,cuts=cuts,partition=partition,graded=bool(recipe.get("grade")),ev=recipe["render_ev"])


if __name__ == "__main__":
    import PyOpenColorIO as ocio
    if ocio.__version__!="2.6.0":
        raise ValueError("Use OCIO 2.6")
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    for path in ("aces1","aces2"):
        h.sdr_paths._ocio_processor(path)
    previous = prior()
    with args.out.open("x") as f, ThreadPoolExecutor(max_workers=3) as pool:
        for result in pool.map(lambda job:measure(job,previous),h.jobs()):
            print(json.dumps(result,allow_nan=False),file=f,flush=True)
