"""Registered H9 offline known-version ACES transfer experiment."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np

from tools.h0.h9_support import sc, hdr_io, MANIFEST, inputs, read_pair, primary
from tools.h0.metrics import picture, W
from tools.t3.fir_picture import master, FOLDER, decoded, QaMeter, Encoding, load_config, stats
from tools.t3.shadow_fir import LUT, requantize
from pipeline import sdr_paths

ARMS = ("version","metadata")
REG = sc.REPO/"configs/experiments/h9_aces_inverse_1_5.json"
LIMIT = LUT[np.argmin(abs(LUT-1000))]


def inverse(recipe):
    x = np.r_[0.,np.geomspace(2.**-16,64.,16384)]
    neutral = np.repeat(x[:,None,None],3,axis=2).astype(np.float32)
    encoded = sdr_paths.render_codes(neutral,recipe)[:,0,:]
    table = []
    for v in encoded.T:
        code, idx = np.unique(np.maximum.accumulate(v),return_index=True)
        if len(code) < 2 or not np.isfinite(code).all():
            raise ValueError("Degenerate neutral ramp")
        table.append(np.interp(np.arange(65536)/65535.,code,x[idx]))
    return np.stack(table)


def adjust(rgb, codes, table):
    peak = codes.max(-1)/257.
    maximum = rgb.max(-1)
    use = (peak > 165) & (peak < 250) & (maximum > 0) & (maximum <= 1000)
    p = rgb[use]
    q = codes[use]
    estimate = table[np.arange(3),q] @ sc.W709 * 203
    t = np.clip((peak[use]-165)/55.,0,1)
    ev = np.log2(np.clip(estimate/(p @ W),.25,4.))
    gain = np.minimum(np.exp2(ev*t*t*(3-2*t)),1000/maximum[use])
    out = rgb.copy()
    out[use] = requantize(p,p*gain[:,None])
    if np.any(out[use] > LIMIT):
        raise ValueError("New excursion")
    return out


def jobs():
    support = (sc.REPO/"reports/h0/h9_support.json").read_bytes()
    if hashlib.sha256(support).hexdigest() != json.loads(REG.read_bytes())["support_sha256"]:
        raise ValueError("Changed support")
    rows = {sc.sd.name_of(r):r for r in inputs(MANIFEST)}
    old = {}
    for line in (FOLDER/"smoothing_check.jsonl").read_bytes().splitlines():
        if b"tears" in line.lower():
            continue
        r = json.loads(line)
        if r["kind"] == "real" and r["variant"] == "shipped":
            old[r["clip"]] = r
    eligible = [r for r in json.loads(support)["rows"] if r["eligible"] and r["look"] in ("aces1","aces2")]
    if len(eligible) != 20 or len({r["clip"] for r in eligible}) != 20:
        raise ValueError("Missing clips")
    return [(r,rows[r["clip"]],old[r["clip"]]) for r in eligible]


def measure(job):
    info,row,old = job
    name = info["clip"]
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    movie = FOLDER/(name+".shipped.mkv")
    meta = json.loads(movie.with_suffix(".part.mkv.json").read_bytes())
    cuts = meta["scene_cuts"]
    light = master.decode_master(movie,1280,720)
    if (light.shape != (9,720,1280,3) or meta["source_curve"] != "bt1886_shoulder"
            or Path(meta["source"]).name != name+".sdr.mkv" or meta["mastering_peak_nits"] != 1000):
        raise ValueError("Master mismatch "+name)
    codes = decoded(FOLDER/(name+".sdr.mkv"),light.shape)
    cfg = load_config(None)
    meters = {k:QaMeter(Encoding("rec2020",1.,"display"),cfg,None,cuts) for k in ("shipped",*ARMS)}
    motion = {k:[] for k in meters}
    summaries = {k:dict(changed=0,original_low=0) for k in meters}
    previous = {}
    for i,(p,c) in enumerate(zip(light,codes,strict=True)):
        src,ref,md = read_pair(row,i,storage)
        recipe = md["sdr_render"]
        if i == 0:
            first = recipe
            tables = dict(version=inverse(dict(path=info["look"],render_ev=0.)),metadata=inverse(recipe))
        if recipe != first or recipe["path"] != info["look"] or md["clipped_fraction"] or md["pose"]["ev"] != 0:
            raise ValueError("Unexpected recipe or ceiling "+name)
        use = primary(src,ref)
        log = np.log2(np.maximum(ref @ W,.005))
        moving = None
        if i and i not in cuts:
            moving = use & last_use & (abs(log-last_log) > .10)
        low = src.max(-1) <= 165
        for k,meter in meters.items():
            out = p if k=="shipped" else adjust(p,c,tables[k])
            meter.add(out.astype(np.float32),frame_number=i,source_codes=src)
            err = np.log2(np.maximum(out @ W,.005))-log
            if moving is not None:
                motion[k].append(abs(err[moving]-previous[k][moving]))
            previous[k] = err
            changed = np.any(out != p,axis=-1)
            a = summaries[k]
            a["changed"] += int(changed.sum())
            a["original_low"] += int((low & changed).sum())
            if i == 4:
                a["picture"] = picture(out[None],ref[None],src[None])
                if a["picture"]["primary"]["pixels"] != info["n"]:
                    raise ValueError("Changed primary mask")
                a["active"] = int((changed & use).sum())
        last_use,last_log = use,log
    for k,meter in meters.items():
        samples = np.concatenate(motion[k]) if motion[k] else np.empty(0)
        summaries[k].update(bands={b:stats(h,cfg) for b,h in meter.bands.items()},
                            motion_pairs=len(samples),motion=float(np.quantile(samples,.95)) if samples.size else None)
    for band,v in summaries["shipped"]["bands"].items():
        q = v["p95"]
        if (None if q is None else round(q,6)) != old["p95"][band] or v["result"] != old["verdict"][band]:
            raise ValueError("Shipped mismatch "+name+" "+band)
    print(name,"verified",flush=True)
    return dict(**info,cuts=cuts,**summaries)


if __name__ == "__main__":
    import PyOpenColorIO as ocio
    if ocio.__version__ != "2.6.0":
        raise ValueError("Use the OCIO 2.6 development environment")
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    for path in ("aces1","aces2"):
        sdr_paths._ocio_processor(path)
    with args.out.open("x") as f, ThreadPoolExecutor(max_workers=3) as pool:
        for result in pool.map(measure,jobs()):
            print(json.dumps(result,allow_nan=False),file=f,flush=True)
