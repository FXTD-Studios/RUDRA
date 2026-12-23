"""Factorial shadow lift and filtering comparison on supported AgX development clips."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np

from tools.t3 import anchored_toe as anchor
from tools.t3.fir_picture import sc, FOLDER, MANIFEST, inputs, decoded, hdr_io, master
from tools.t3.shadow_factor import metrics, screen

REPORTS = sc.REPO/"reports/h0"


def lift_only(rgb, codes, history, cut):
    return anchor.toe.requantize(rgb, anchor.lift(rgb, codes.max(-1)/257.))


def filter_only(rgb, codes, history, cut):
    peak = codes.max(-1)
    safe = (peak >= 40*257) | (peak == 0)
    out = history.apply(rgb, codes, cut)
    out[safe] = rgb[safe]
    return anchor.toe.requantize(rgb, out)


def colour(base, new, touched):
    a, b = base[touched], new[touched]
    x, y = a.sum(-1), b.sum(-1)
    m = (x > 0) & (y > 0)
    delta = np.abs(a[m]/x[m,None]-b[m]/y[m,None]).max(-1)
    return dict(colour_p95=float(np.quantile(delta,.95)) if delta.size else None,
                lost=int(((x > 0) & (y <= 0)).sum()), positive=int(m.sum()))


def decision(r, stability=False):
    a,b = r["shipped"], r["candidate"]
    fails, missing = list(r["failed"]), list(r["missing"])
    if stability:
        fails = [k for k in fails if k != "level"]
        if b["mae"] > a["mae"]+.01:
            fails.append("level regression")
        if b["bands"]["shadows"]["p95"] > a["bands"]["shadows"]["p95"]:
            fails.append("p95 regression")
    if b["lost"] or (b["colour_p95"] is not None and b["colour_p95"] > .005):
        fails.append("colour")
    if r["changed"] < 1000 or b["colour_p95"] is None:
        missing.append("changed locations")
    return dict(failed=fails, missing=missing, verdict="FAIL" if fails else "INCOMPLETE" if missing else "PASS")


def summarize(rows):
    if len(rows) != 4 or len({r["clip"] for r in rows}) != 4 or sum(r["control"] for r in rows) != 2:
        raise ValueError("Incomplete or duplicate results")
    def count(arm, gate):
        return sum(r[arm][gate]["verdict"] == "PASS" for r in rows)
    improved = [r["clip"] for r in rows if r["filter"]["candidate"]["bands"]["shadows"]["p95"]
                < r["shipped"]["bands"]["shadows"]["p95"]]
    stability = count("filter", "stability")
    return dict(brightness_passes={k:count(k, "brightness") for k in ("lift","filter","both")},
                stability_passes=stability, filter_improved=improved,
                filter_stability_passed=stability == 4 and bool(improved))


def sample():
    rows = {sc.sd.name_of(r):r for r in inputs(MANIFEST)}
    old = {}
    for line in (FOLDER/"smoothing_check.jsonl").read_bytes().splitlines():
        if b"tears" in line.lower():
            continue
        r = json.loads(line)
        if r["clip"] in rows and r["kind"]=="real" and r["variant"]=="shipped" and r["look"]=="agx":
            old[r["clip"]] = r
    names = sorted(k for k,v in old.items() if v["verdict"]["shadows"] != "NOT_MEASURED")
    if len(rows) != 86 or len(old) != 10 or len(names) != 4 or len({rows[k]["scene_id"] for k in names}) != 4:
        raise ValueError("Unexpected AgX sample")
    return [(k,rows[k],old[k]) for k in names], sorted(set(old)-set(names))


def load_job(job):
    name,row,old = job
    src = FOLDER/(name+".sdr.mkv")
    movie = FOLDER/(name+".shipped.mkv")
    md = json.loads(movie.with_suffix(".part.mkv.json").read_bytes())
    if md["temporal_smoothing"] != .25 or Path(md["source"]).name != src.name or md["timing"]["frames"] != 9:
        raise ValueError("Incorrect source")
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    base = master.decode_master(movie,1280,720)
    codes = decoded(src,base.shape)
    sources, refs = [], []
    for i,(sp,tp) in enumerate(zip(row["sdr_frames"],row["hdr_frames"],strict=True)):
        m = json.loads((MANIFEST.parent/"meta"/(Path(tp).stem+".json")).read_bytes())
        if (m["stem"] != Path(sp).stem or m["stem"] != Path(tp).stem or m["frame"] != i
                or m["clipped_fraction"] or m["sdr_render"]["path"] != "agx"):
            raise ValueError("Metadata mismatch "+name)
        s,t = (cv2.cvtColor(cv2.imread(p,cv2.IMREAD_UNCHANGED),cv2.COLOR_BGR2RGB) for p in (sp,tp))
        ref = hdr_io.decode_hdr_u16(t,storage)
        if abs(float(ref.max())*203/m["peak_nits"]-1) > .001:
            raise ValueError("Reference scale mismatch")
        sources.append(s)
        refs.append(ref)
    a = metrics(base,refs,sources,md["scene_cuts"],hashlib.sha256(base).hexdigest())
    a["drops"] = anchor.toe.drops(codes.max(-1)/257.,base @ sc.W2020)
    for k in ("pu_-3ev","pu_+3ev","trail"):
        if abs(a[k]-old["trail_p95" if k=="trail" else k]) > 1e-5:
            raise ValueError("Historical picture mismatch")
    for k,v in a["bands"].items():
        q = v["p95"]
        if (None if q is None else round(q,6)) != old["p95"][k] or v["result"] != old["verdict"][k]:
            raise ValueError("Historical meter mismatch")
    return (dict(clip=name,shipped=a,source=screen.digest(src),master=screen.digest(movie)),
            codes,base,None,sources,refs)


def measure(job):
    data = load_job(job)
    record = data[0]
    name = record["clip"]
    prior = {r["clip"]:r for r in map(json.loads,(REPORTS/"g02_anchored_toe.jsonl").read_bytes().splitlines())}
    record["control"] = name in prior
    for key,fn in (("lift",lift_only),("filter",filter_only),("both",anchor.correct)):
        r = anchor.evaluate(data, transform=fn, extra_metrics=colour)
        if key=="both" and name in prior:
            if any(r[k]["digest"] != prior[name][k]["digest"] for k in ("shipped","candidate")):
                raise ValueError("Historical pixels changed")
        r["brightness"] = decision(r)
        if key=="filter":
            r["stability"] = decision(r,True)
        record[key] = {k:v for k,v in r.items() if k not in ("shipped","clip","failed","missing","passed")}
        print(name,key,"brightness",r["brightness"]["verdict"],
              "stability",r.get("stability",{}).get("verdict","n/a"),flush=True)
    arms = [record["shipped"]]+[record[k]["candidate"] for k in ("lift","filter","both")]
    record["interaction"] = {}
    for key,fn in (("mae",lambda v:v["mae"]),("p95",lambda v:v["bands"]["shadows"]["p95"])):
        a,l,f,b = map(fn,arms)
        record["interaction"][key] = b-l-f+a
    return record


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    jobs, missing = sample()
    args.out.mkdir()
    screen.dump(args.out/"unsupported.json",missing)
    with (args.out/"results.jsonl").open("x") as f, ThreadPoolExecutor(max_workers=2) as pool:
        for row in pool.map(measure,jobs):
            print(json.dumps(row,allow_nan=False),file=f,flush=True)
    rows = list(map(json.loads,(args.out/"results.jsonl").read_bytes().splitlines()))
    screen.dump(args.out/"summary.json",summarize(rows))
