"""H11 offline two-pass highlight gain experiment. OCIO 2.6 development only."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np

from tools.h0 import h10_aces as prev
from tools.h0.h10_aces import h

REG = prev.ROOT/"configs/experiments/h11_shot_gain_1_5.json"
ARMS = ("known", "blind")
GRID = (slice(1,None,4),slice(1,None,4))


def prior():
    data = (prev.ROOT/"reports/h0/h10_aces.jsonl").read_bytes()
    if hashlib.sha256(data).hexdigest() != json.loads(REG.read_bytes())["h10_sha256"]:
        raise ValueError("H10 evidence changed")
    return {r["clip"]:r for r in map(json.loads,data.splitlines())}


def median(values, minimum):
    return float(np.median(values)) if len(values) >= minimum else None


def neutral(table, codes):
    return table[np.arange(3),codes] @ h.sc.W709


def blind_y(tables, codes):
    return np.sqrt(neutral(tables[0],codes)*neutral(tables[1],codes))


def blind_ev(codes, tables):
    estimates = []
    for c in codes:
        grid = c[GRID]
        y = grid @ h.sc.W709/257.
        valid = (y>=16) & (y<=235) & (grid.max(-1)<250*257)
        light = blind_y(tables, grid[valid])
        if len(light)>=50:
            estimates.append(float(np.median(np.log2(np.maximum(light,1e-12)/.18))))
    return (float(np.clip(np.median(estimates),-2,2)) if len(estimates)>=5 else None),len(estimates)


def shot_gain(light, codes, estimator, ev):
    values = []
    counts = []
    for p,c in zip(light,codes,strict=True):
        x,q = p[GRID],c[GRID]
        peak = x.max(-1)
        selected = (prev.weight(q)>=.5) & (peak>0) & (peak<=1000)
        counts.append(int(selected.sum()))
        if counts[-1] >= 50 and ev is not None:
            ratio = estimator(q[selected])*203/(x[selected] @ h.W)
            stop = np.log2(np.maximum(ratio,1e-12))-ev
            values.append(float(np.median(np.clip(stop,-2,2))))
    return dict(gain=median(values,5),counts=counts,frame_gains=values)


def apply(rgb,w,gain):
    if gain is None or gain == 0:
        return rgb
    peak = rgb.max(-1)
    use = (w>0) & (peak>0) & (peak<=1000)
    x = rgb[use]
    factor = np.minimum(np.exp2(gain*w[use]),1000/peak[use])
    out = rgb.copy()
    out[use] = h.requantize(x,x*factor[:,None])
    if np.any(out[use] > h.LIMIT):
        raise ValueError("Peak violation")
    return out


def measure(job,old,tables):
    info,row,_ = job
    name = info["clip"]
    storage = h.hdr_io.HDRStorage.from_dict(json.loads((h.MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    movie = h.FOLDER/(name+".shipped.mkv")
    meta = json.loads(movie.with_suffix(".part.mkv.json").read_bytes())
    if (meta["scene_cuts"] != [0] or old["cuts"] != [0] or meta["source_curve"]!="bt1886_shoulder"
            or meta["mastering_peak_nits"]!=1000 or meta["timing"]["frames"]!=9):
        raise ValueError("Requires a single original shot")
    light = h.master.decode_master(movie,1280,720)
    codes = h.decoded(h.FOLDER/(name+".sdr.mkv"),(9,720,1280,3))
    # Metadata-free prepass finishes before the recipe or references are read.
    ev,n = blind_ev(codes,tables)
    blind = shot_gain(light,codes,lambda q:blind_y(tables,q),ev)
    stem = Path(row["hdr_frames"][0]).stem
    recipe = json.loads((h.MANIFEST.parent/"meta"/(stem+".json")).read_bytes())["sdr_render"]
    table = h.inverse(recipe)
    known = shot_gain(light,codes,lambda q:neutral(table,q),0.)
    gains = dict(blind=blind,known=known)
    cfg = h.load_config(None)
    meters = {k:h.QaMeter(h.Encoding("rec2020",1.,"display"),cfg,None,[0]) for k in ("shipped",*ARMS)}
    result = {k:dict(changed=0,original_low=0) for k in meters}
    errors = {k:[] for k in (*meters,"continuous")}
    last = {}
    away,plateau = [],[]
    for i,(p,c) in enumerate(zip(light,codes,strict=True)):
        src,ref,md = h.read_pair(row,i,storage)
        if (md["sdr_render"]!=recipe or recipe["path"]!=info["look"] or md["pose"]["ev"]!=0
                or md["clipped_fraction"] or recipe["render_ev"]!=old["ev"]):
            raise ValueError("Changed source")
        use = h.primary(src,ref)
        protected = src.max(-1)<=165
        log = np.log2(np.maximum(ref @ h.W,.005))
        peak = c.max(-1)
        w = prev.weight(c)
        if i:
            motion = use & last_use & (abs(log-last_log)>.10)
            outside = ~prev.crosses(peak[motion],last_peak[motion])
            away.append(outside)
            plateau.append(outside & (w[motion]>=.99) & (last_w[motion]>=.99))
        for k in errors:
            if k=="shipped":
                out = p
            elif k=="continuous":
                out = prev.continuous(p,c,table)
            else:
                out = apply(p,w,gains[k]["gain"])
            err = np.log2(np.maximum(out @ h.W,.005))-log
            if i:
                errors[k].append(abs(err[motion]-last[k][motion]))
            last[k] = err
            if k not in meters:
                continue
            meters[k].add(out.astype(np.float32),frame_number=i,source_codes=src)
            changed = np.any(p!=out,axis=-1)
            a = result[k]
            a["changed"] += int(changed.sum())
            a["original_low"] += int((protected & changed).sum())
            if i==4:
                a["picture"] = h.picture(out[None],ref[None],src[None])
                if a["picture"]["primary"]["pixels"]!=info["n"]:
                    raise ValueError("Primary support changed")
                a["active"] = int((changed & use).sum())
        last_use,last_log,last_peak,last_w = use,log,peak,w
    away,plateau = np.concatenate(away),np.concatenate(plateau)
    parts = {}
    for k,v in errors.items():
        x = np.concatenate(v)
        q = float(np.quantile(x,.95)) if x.size else None
        parts[k] = dict(away=prev.subset(x[away]),plateau=prev.subset(x[plateau]),all=prev.subset(x))
        if k=="continuous":
            expected = old[k]["motion"]
            if (len(x)!=old[k]["motion_pairs"] or (q!=expected and
                    (None in (q,expected) or abs(q-expected)>1e-8))
                    or parts[k]["away"]!=old["partition"][k]["other"]):
                raise ValueError("H10 motion mismatch "+name)
        else:
            result[k].update(motion=q,motion_pairs=len(x),
                             bands={b:h.stats(hist,cfg) for b,hist in meters[k].bands.items()})
    if result["shipped"]!=old["shipped"]:
        raise ValueError("Baseline mismatch "+name)
    print(name,"verified",flush=True)
    return dict(**info,**result,gains=gains,estimated_ev=ev,ev_frames=n,recorded_ev=recipe["render_ev"],parts=parts)


if __name__=="__main__":
    import PyOpenColorIO as ocio
    if ocio.__version__!="2.6.0":
        raise ValueError("Use OCIO 2.6")
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    tables = [h.inverse(dict(path=k,render_ev=0.)) for k in ("aces1","aces2")]
    old = prior()
    with args.out.open("x") as f, ThreadPoolExecutor(max_workers=3) as pool:
        for record in pool.map(lambda j:measure(j,old[j[0]["clip"]],tables),h.jobs()):
            print(json.dumps(record,allow_nan=False),file=f,flush=True)
