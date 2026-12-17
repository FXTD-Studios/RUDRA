"""H13 offline test of a bounded log-luminance adjustment, known request only."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import cv2
import numpy as np

from tools.h0.h12_motion import h, prev, shot, history
from tools.h0 import h12_ramp as ramp


def tent(y,gain):
    log = np.log2(np.maximum(y,1.e-12)/100.)
    room = .5*np.minimum(log,np.log2(6.)-log)
    return np.sign(gain)*np.clip(room,0.,abs(gain))


def adjust(rgb,codes,gain):
    if gain is None or gain==0:
        return rgb
    peak = codes.max(-1)/257.
    luma = (codes @ h.sc.W709)/257.
    guards = prev.smooth((luma-167)/28)*prev.smooth((250-peak)/20)
    y = rgb @ h.W
    ev = tent(y,gain)*guards
    maximum = rgb.max(-1)
    use = (ev!=0) & (maximum<=1000) & (peak>165) & (peak<250)
    x = rgb[use]
    factor = np.minimum(np.exp2(ev[use]),1000/maximum[use])
    result = rgb.copy()
    result[use] = h.requantize(x,x*factor[:,None])
    if np.any(result[use]>h.LIMIT):
        raise ValueError("Peak violation")
    return result


def ramp_check(folder):
    original = json.loads((prev.ROOT/"reports/h0/h12_ramp.json").read_bytes())
    src = folder/"chart/ramp.mkv"
    movie = folder/"chart"/("ramp_"+ramp.screen.DEFAULT+".mkv")
    if (ramp.screen.digest(src)!=original["input_hash"] or
            ramp.screen.digest(movie)!=original["output_hash"]):
        raise ValueError("Synthetic input changed")
    shape = ramp.ramp().shape
    codes = h.decoded(src,shape)[-1,64,4::8]
    base = ramp.screen.decode(movie,shape)[-1,64,4::8]
    if ramp.inspect(base,codes,0.,adjust)!=original["control"]:
        raise ValueError("Zero control mismatch")
    rows = []
    for r in original["rows"]:
        if ramp.inspect(base,codes,r["gain"])["drops"]!=r["drops"]:
            raise ValueError("H12 ramp mismatch")
        rows.append(dict(clip=r["clip"],**ramp.inspect(base,codes,r["gain"],adjust)))
    if len(rows)!=14 or any(x["eligible"]!=77 for x in rows):
        raise ValueError("Ramp coverage mismatch")
    return dict(rows=rows,passed=all(x["passed"] for x in rows))


def measure(job,old):
    info,row,_ = job
    name = info["clip"]
    storage = h.hdr_io.HDRStorage.from_dict(json.loads((h.MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    movie = h.FOLDER/(name+".shipped.mkv")
    meta = json.loads(movie.with_suffix(".part.mkv.json").read_bytes())
    if meta["scene_cuts"]!=[0] or meta["source_curve"]!="bt1886_shoulder" or meta["mastering_peak_nits"]!=1000:
        raise ValueError("Changed master metadata")
    light = h.master.decode_master(movie,1280,720)
    codes = h.decoded(h.FOLDER/(name+".sdr.mkv"),(9,720,1280,3))
    gain = old["gains"]["known"]["gain"]
    cfg = h.load_config(None)
    meters = {k:h.QaMeter(h.Encoding("rec2020",1.,"display"),cfg,None,[0]) for k in ("shipped","bounded")}
    result = {k:dict(changed=0,original_low=0) for k in meters}
    errors = {k:[] for k in (*meters,"known")}
    last,away,plateau = {},[],[]
    for i,(p,c) in enumerate(zip(light,codes,strict=True)):
        src,ref,md = h.read_pair(row,i,storage)
        if md["clipped_fraction"] or md["sdr_render"]["path"]!=info["look"] or md["pose"]["ev"]!=0:
            raise ValueError("Reference mismatch")
        use = h.primary(src,ref)
        log = np.log2(np.maximum(ref @ h.W,.005))
        peak = c.max(-1)
        w = prev.weight(c)
        low = src.max(-1)<=165
        if i:
            motion = use & last_use & (abs(log-last_log)>.10)
            outside = ~prev.crosses(peak[motion],last_peak[motion])
            away.append(outside)
            plateau.append(outside & (w[motion]>=.99) & (last_weight[motion]>=.99))
        for k in errors:
            out = p if k=="shipped" else (adjust(p,c,gain) if k=="bounded" else shot.apply(p,w,gain))
            err = np.log2(np.maximum(out @ h.W,.005))-log
            if i:
                errors[k].append(abs(err[motion]-last[k][motion]))
            last[k] = err
            if k not in meters:
                continue
            meters[k].add(out.astype(np.float32),frame_number=i,source_codes=src)
            changed = np.any(out!=p,axis=-1)
            a = result[k]
            a["changed"] += int(changed.sum())
            a["original_low"] += int((low & changed).sum())
            if i==4:
                a["picture"] = h.picture(out[None],ref[None],src[None])
                if a["picture"]["primary"]["pixels"]!=info["n"]:
                    raise ValueError("Primary support mismatch")
                a["active"] = int((use & changed).sum())
        last_use,last_log,last_peak,last_weight = use,log,peak,w
    away,plateau = np.concatenate(away),np.concatenate(plateau)
    parts = {}
    for k,v in errors.items():
        x = np.concatenate(v)
        parts[k] = dict(all=prev.subset(x),away=prev.subset(x[away]),plateau=prev.subset(x[plateau]))
        if k!="bounded" and parts[k]!=old["parts"][k]:
            raise ValueError("Historical residual mismatch "+name)
        if k in meters:
            result[k].update(motion=float(np.quantile(x,.95)) if len(x) else None,motion_pairs=len(x),
                             bands={b:h.stats(hist,cfg) for b,hist in meters[k].bands.items()})
    if result["shipped"]!=old["shipped"]:
        raise ValueError("Historical scores changed")
    print(name,"verified",flush=True)
    return dict(**info,**result,gain=gain,parts=parts)


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("ramp",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    old = history()
    args.out.mkdir()
    control = ramp_check(args.ramp)
    ramp.screen.dump(args.out/"ramp.json",control)
    print("Neutral ramp",control["passed"],flush=True)
    with (args.out/"results.jsonl").open("x") as f, ThreadPoolExecutor(max_workers=3) as pool:
        for r in pool.map(lambda j:measure(j,old[j[0]["clip"]]),h.jobs()):
            print(json.dumps(r,allow_nan=False),file=f,flush=True)
