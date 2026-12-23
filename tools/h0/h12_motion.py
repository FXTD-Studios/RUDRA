"""H12 dev-only decomposition of signed moving-highlight residuals."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np

from tools.h0 import h11_shot as shot
from tools.h0.h11_shot import h, prev

REG = prev.ROOT/"configs/experiments/h12_motion_attribution_1_5.json"
FACTORS = ("knee","luma","fade","eligibility")
ARMS = ("known","continuous")


def history():
    data = (prev.ROOT/"reports/h0/h11_shot.jsonl").read_bytes()
    if hashlib.sha256(data).hexdigest()!=json.loads(REG.read_bytes())["h11_sha256"]:
        raise ValueError("Changed H11 record")
    return {r["clip"]:r for r in map(json.loads,data.splitlines())}


def product_split(a,b):
    """Equal-order marginal contributions via exact integration of a cubic.

    For each changed factor, integrate the product of the other three
    along the straight path. Each subset of k earlier changes has weight
    integral(t**k * (1-t)**(3-k)) = k! (3-k)!/4!.
    """
    if a.shape!=b.shape or a.shape[0]!=4:
        raise ValueError("Expected four matched factors")
    d = b-a
    result = np.zeros_like(d,dtype=float)
    for t in (.5-.5/np.sqrt(3),.5+.5/np.sqrt(3)):
        x = a+t*d
        for j in range(4):
            result[j] += .5*d[j]*x[(j+1)%4]*x[(j+2)%4]*x[(j+3)%4]
    return result


def size(x):
    return float(np.max(np.abs(x),initial=0.))


def endpoint(p,c,truth,table,gain):
    top = c.max(-1)
    peak = top/257.
    luma = (c @ h.sc.W709)/257.
    mx = p.max(-1)
    eligible = (mx>0) & (mx<=1000)
    factors = np.stack([prev.smooth((peak-165)/55),prev.smooth((luma-167)/28),
                        prev.smooth((250-peak)/20),eligible.astype(float)])
    w = np.prod(factors,axis=0)
    y = p @ h.W
    log = np.log2(np.maximum(y,.005))
    target = shot.neutral(table,c)*203.
    ratio = np.divide(target,y,out=np.ones_like(y),where=y>0)
    pixel = np.log2(np.clip(ratio,.25,4.))
    result = dict(base=log-truth,factors=factors,w=w,top=top,raw_weight=prev.weight(c))
    for k,g in (("known",np.full_like(w,gain if gain is not None else 0.)),("continuous",pixel)):
        requested = w*g
        allowed = np.log2(1000./np.where(eligible,mx,1000.))
        limited = np.minimum(requested,allowed)
        actual = shot.apply(p,result["raw_weight"],gain) if k=="known" else prev.continuous(p,c,table)
        after = np.log2(np.maximum(actual @ h.W,.005))
        # The scoring floor can move independently of PQ rounding.
        pre = np.log2(np.maximum(y*np.exp2(limited),.005))
        result[k] = dict(err=after-truth,g=g,cap=limited-requested,
                         floor=pre-log-limited,rounding=after-pre)
    return result


def decompose(a,b):
    base = b["base"]-a["base"]
    away = ~prev.crosses(a["top"],b["top"])
    plateau = away & (a["raw_weight"]>=.99) & (b["raw_weight"]>=.99)
    parts = product_split(a["factors"],b["factors"])
    data = dict(shipped=base,away=away,plateau=plateau)
    for k in ARMS:
        x,y = a[k],b[k]
        avg = .5*(x["g"]+y["g"])
        w = avg*(b["w"]-a["w"])
        variation = .5*(a["w"]+b["w"])*(y["g"]-x["g"])
        delta = {key:y[key]-x[key] for key in ("cap","floor","rounding")}
        residual = y["err"]-x["err"]
        closure = residual-base-w-variation-sum(delta.values())
        if max(size(closure),size(w-avg*parts.sum(axis=0)))>1e-9:
            raise ValueError("Residual decomposition failed")
        data[k] = residual
        data[k+"_closure"] = abs(closure)
        for key,v in dict(weight=w,gain=variation,**delta,**dict(zip(FACTORS,avg*parts))).items():
            data[k+"_"+key] = v
    return data


def verify(data,old):
    for arm in ("shipped",*ARMS):
        for key in ("all","away","plateau"):
            values = data[arm] if key=="all" else data[arm][data[key]]
            current = prev.subset(abs(values))
            expected = old["parts"][arm][key]
            q,t = current["p95"],expected["p95"]
            if (current["n"]!=expected["n"] or current["tail"]!=expected["tail"]
                    or (q!=t and (None in (q,t) or abs(q-t)>1e-8))):
                raise ValueError("H11 motion drift "+old["clip"]+" "+arm+" "+key)


def describe(data,arm):
    base,out = data["shipped"],data[arm]
    before,after = abs(base)>.10,abs(out)>.10
    new = ~before & after
    removed = before & ~after
    components = {}
    for k in ("weight","gain","cap","floor","rounding",*FACTORS):
        d = data[arm+"_"+k]
        virtual = abs(out-d)
        components[k] = dict(abs_p95=prev.subset(abs(d))["p95"],maximum=size(d),
                             rescued=int((new & (virtual<=.10)).sum()),
                             introduced=int((~after & (virtual>.10)).sum()),
                             without=prev.subset(virtual))
    return dict(residual=prev.subset(abs(out)),new=int(new.sum()),removed=int(removed.sum()),
                retained=int((before & after).sum()),components=components,
                closure=size(data[arm+"_closure"]))


def measure(job,old):
    info,row,_ = job
    name = info["clip"]
    storage = h.hdr_io.HDRStorage.from_dict(json.loads((h.MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    movie = h.FOLDER/(name+".shipped.mkv")
    meta = json.loads(movie.with_suffix(".part.mkv.json").read_bytes())
    if meta["scene_cuts"]!=[0] or meta["source_curve"]!="bt1886_shoulder" or meta["mastering_peak_nits"]!=1000:
        raise ValueError("Changed shot")
    light = h.master.decode_master(movie,1280,720)
    codes = h.decoded(h.FOLDER/(name+".sdr.mkv"),(9,720,1280,3))
    frames = []
    for i in range(9):
        src,ref,md = h.read_pair(row,i,storage)
        if i==0:
            recipe = md["sdr_render"]
            table = h.inverse(recipe)
            prepass = shot.shot_gain(light,codes,lambda q:shot.neutral(table,q),0.)
            if prepass!=old["gains"]["known"]:
                raise ValueError("Shot gain mismatch "+name)
            gain = prepass["gain"]
        if (md["sdr_render"]!=recipe or recipe["path"]!=info["look"] or md["pose"]["ev"]!=0
                or md["clipped_fraction"] or recipe["render_ev"]!=old["recorded_ev"]):
            raise ValueError("Changed input")
        use = h.primary(src,ref)
        log = np.log2(np.maximum(ref @ h.W,.005))
        if i:
            mask = use & last_use & (abs(log-last_log)>.10)
            a = endpoint(light[i-1][mask],codes[i-1][mask],last_log[mask],table,gain)
            b = endpoint(light[i][mask],codes[i][mask],log[mask],table,gain)
            frames.append(decompose(a,b))
        last_use,last_log = use,log
    data = {k:np.concatenate([x[k] for x in frames]) for k in frames[0]}
    verify(data,old)
    shipped = prev.subset(abs(data["shipped"]))
    result = dict(clip=name,scene=info["scene"],look=info["look"],gain=gain,shipped=shipped,
                  matched=gain is not None and shipped["n"]>=1000,
                  **{k:describe(data,k) for k in ARMS})
    print(name,"verified",flush=True)
    return result


if __name__=="__main__":
    import PyOpenColorIO as ocio
    if ocio.__version__!="2.6.0":
        raise ValueError("Use OCIO 2.6")
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    for path in ("aces1","aces2"):
        h.sdr_paths._ocio_processor(path)
    old = history()
    with args.out.open("x") as f, ThreadPoolExecutor(max_workers=3) as pool:
        for record in pool.map(lambda j:measure(j,old[j[0]["clip"]]),h.jobs()):
            print(json.dumps(record,allow_nan=False),file=f,flush=True)
