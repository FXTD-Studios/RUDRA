"""Measure the size of protected pixel threshold crossings for H10."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
from tempfile import TemporaryDirectory

import cv2
import numpy as np

from tools.h0.h10_sampling import FORMATS, h, replay


def distances(src, c):
    before = src.max(-1).astype(np.int32)*257
    after = c.max(-1).astype(np.int32)
    risk = (before<=165*257) & (after>165*257) & (after<250*257)
    shift = (after-before)[risk]
    return risk,dict(total=len(shift),small=int((shift<=257).sum()),
                     middle=int(((shift>257)&(shift<=514)).sum()),large=int((shift>514).sum()),
                     maximum=float(shift.max()/257.) if shift.size else 0.)


def measure(job, old):
    info,row,_ = job
    name = info["clip"]
    src = cv2.cvtColor(cv2.imread(row["sdr_frames"][4],cv2.IMREAD_UNCHANGED),cv2.COLOR_BGR2RGB)
    with TemporaryDirectory() as tmp:
        (a,y),(b,z) = [replay(src,Path(tmp)/(fmt+".mkv"),fmt) for fmt in FORMATS]
    if y!=z or not np.array_equal(a,h.decoded(h.FOLDER/(name+".sdr.mkv"),(9,720,1280,3))[4]):
        raise ValueError("Changed sampling pair")
    result = dict(clip=name)
    masks = []
    for fmt,c in zip(FORMATS,(a,b)):
        risk,counts = distances(src,c)
        if (counts["total"]!=old[name][fmt]["original"]["risk"] or
                counts["total"]!=counts["small"]+counts["middle"]+counts["large"]):
            raise ValueError("Mismatch "+name)
        result[fmt] = counts
        masks.append(risk)
    result["shared"] = int((masks[0]&masks[1]).sum())
    return result


def summary(rows):
    result = dict(shared=sum(r["shared"] for r in rows))
    for fmt in FORMATS:
        result[fmt] = {k:sum(r[fmt][k] for r in rows) for k in ("total","small","middle","large")}
        result[fmt]["maximum"] = max(r[fmt]["maximum"] for r in rows)
        result[fmt]["exclusive"] = result[fmt]["total"]-result["shared"]
    a,b = (result[fmt] for fmt in FORMATS)
    diff = b["total"]-a["total"]
    result["supported"] = diff>0 and b["small"]-a["small"]>diff/2 and b["large"]<a["large"]
    return result


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("source",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    old = {r["clip"]:r for r in json.loads(args.source.read_bytes())["rows"]}
    cv2.setNumThreads(1)
    with ThreadPoolExecutor(max_workers=2) as pool:
        rows = list(pool.map(lambda j:measure(j,old),h.jobs()))
    with args.out.open("x") as f:
        json.dump(dict(summary=summary(rows),rows=rows),f,indent=2)
    print(summary(rows))
