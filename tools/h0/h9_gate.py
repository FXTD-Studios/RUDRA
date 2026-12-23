"""Audit where original and decoded highlight cutoffs disagree."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import cv2
import numpy as np

from tools.h0.h9_aces import FOLDER, MANIFEST, decoded, hdr_io, jobs, primary, read_pair


def partition(src, code, mask):
    before = src.max(-1)
    after = code.max(-1)/257.
    low, high = after <= 165, after >= 250
    inside = ~(low | high)
    risk = (before <= 165) & inside
    counts = [int((mask & m).sum()) for m in (low, inside, high)]
    if sum(counts) != mask.sum():
        raise ValueError("Partition mismatch")
    return dict(low=counts[0], inside=counts[1], high=counts[2], risk=int(risk.sum()),
                max_shift=float((after-before)[risk].max()) if risk.any() else None)


def measure(job):
    info,row,_ = job
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    src,ref,_ = read_pair(row,4,storage)
    mask = primary(src,ref)
    if int(mask.sum()) != info["n"]:
        raise ValueError("Mask changed")
    c = decoded(FOLDER/(info["clip"]+".sdr.mkv"),(9,720,1280,3))[4]
    return dict(**info,**partition(src,c,mask))


def summary(rows):
    counts = {k:sum(r[k] for r in rows) for k in ("low","high","inside","risk","n")}
    coverage = counts["inside"]/counts["n"]
    return dict(**counts,coverage=coverage,exposed_clips=sum(r["risk"]>0 for r in rows),
                max_shift=max((r["max_shift"] for r in rows if r["risk"]),default=None),
                passed=coverage >= .5 and counts["risk"] == 0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    with ThreadPoolExecutor(max_workers=3) as pool:
        rows = list(pool.map(measure,jobs()))
    groups = {k:summary([r for r in rows if k=="pooled" or r["look"]==k])
              for k in ("pooled","aces1","aces2")}
    with args.out.open("x") as f:
        json.dump(dict(groups=groups,rows=rows),f,indent=2,allow_nan=False)
    print(groups)
