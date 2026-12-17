"""Summarize 24-frame QA cost and decode each unique exported bitstream."""
import hashlib
import json
import sys
from pathlib import Path
from statistics import median

import numpy as np

from rudra.delivery.exr import read_exr
from tools.g13.extended_delivery import CLI,REG,d,sha
from tools.g13.paired_delivery import compare,decode,stable_neighbours,subset
from tools.g13.isolate import raw


def timing(rows):
    if len(rows)!=6 or [r["qa"] for r in rows]!=[False,True,True,False,False,True]:
        raise ValueError("Unexpected timing order")
    if any(r["target"]!="hdr10" or r["quality"]!="qp4" for r in rows):
        raise ValueError("Unexpected profile")
    if len({(r["decoded"],r["maxcll"],r["maxfall"]) for r in rows})!=1:
        raise ValueError("Picture or metadata changed")
    off,on=[median(r["seconds"] for r in rows if r["qa"]==v) for v in (False,True)]
    return dict(off=off,on=on,overhead=on/off-1,within_budget=on<=1.1*off,
                off_peak=max(r["peak"] for r in rows if not r["qa"]),
                on_peak=max(r["peak"] for r in rows if r["qa"]))


def analyze(root,size):
    w,h={"HD":(1920,1080),"UHD":(3840,2160)}[size]
    shape=(24,h,w)
    rgb=np.empty((*shape,3),np.float32)
    for i in range(24):
        rgb[i]=read_exr(root/size/f"{i:04}.exr")[0]
    ref=rgb@d.W
    mask=stable_neighbours(rgb,ref)
    del rgb
    rows=[]
    streams={}
    for i in range(9):
        stem=root/f"{size}_{i}"
        r=json.loads(stem.with_suffix(".json").read_bytes())
        movie=root/r["file"]
        if sha(movie)!=r["sha256"] or r["exit"]!=0:
            raise ValueError(("Output changed or failed",movie))
        meta=json.loads(stem.with_suffix(".stdout").read_bytes())
        if meta["input_colour"]!=dict(primaries="rec2020",nits_scale=1,how_known="user",strict=True):
            raise ValueError("Input colour")
        expected = ([("hdr10","qp4",k=="B") for k in "ABBAAB"] +
                    [("hdr10","shipped",True),("hlg","shipped",True),("hlg","qp4",True)])[i]
        if (r["target"],r["quality"],r["qa"]) != expected or movie.stem != stem.name:
            raise ValueError("Mismatched run")
        if meta["target"] != r["target"] or meta["frames"] != 24 or not meta["tags_verified"]:
            raise ValueError("Output metadata changed")
        if any(meta[key] != r[key] for key in ("maxcll","maxfall")):
            raise ValueError("Light metadata changed")
        if r["qa"]:
            report = json.loads((root/f"{stem.name}_qa.json").read_bytes())
            if report["render"]["sha256"] != r["sha256"] or report["verdict"] != r["verdict"]:
                raise ValueError("QA linkage")
            r["review"] = {c["id"]:c["value"] for c in report["checks"] if c["verdict"]=="REVIEW"}
            r["failed"] = [c["id"] for c in report["checks"] if c["verdict"]=="FAIL"]
            r["unmeasured"] = [c["id"] for c in report["checks"] if c["verdict"]=="NOT_MEASURED"]
        if r["sha256"] not in streams:
            y=decode(movie,r["target"],shape)
            metrics=compare(ref,y)
            metrics["neighbourhood"]=subset(mask,y)
            del y
            data=raw(movie)
            if len(data)!=24*h*w*3:
                raise ValueError("Frame count")
            streams[r["sha256"]]=dict(decoded=hashlib.sha256(data).hexdigest(),metrics=metrics)
            del data
        rows.append(dict(r,**streams[r["sha256"]]))
        print(size,i,r["quality"],rows[-1]["metrics"]["p95"],flush=True)
    if {(r["target"],r["quality"]) for r in rows}!={(t,q) for t in ("hdr10","hlg") for q in ("qp4","shipped")}:
        raise ValueError("Missing comparison")
    source=Path("G:/datasets/g13_speed")/f"out_{size}_ffv1rgb16_1.mkv"
    return dict(registration=sha(REG),source=sha(source),cli=sha(CLI),frames=24,
                timing=timing(rows[:6]),runs=rows)


if __name__=="__main__":
    data=analyze(Path(sys.argv[1]),sys.argv[2])
    with Path(sys.argv[3]).open("x") as out:
        json.dump(data,out,indent=2,allow_nan=False)
