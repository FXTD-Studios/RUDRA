"""Input-only H10 comparison under paired 8-bit 4:2:0 and 4:4:4 transport."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
from tempfile import TemporaryDirectory

import cv2
import numpy as np

from tools.h0.h10_aces import h, weight
from tools.h0.dev_screen import ffmpeg

FORMATS = ("yuv420p","yuv444p")


def replay(src,path,fmt):
    height,width = src.shape[:2]
    ffmpeg(["-f","rawvideo","-pix_fmt","rgb24","-s",f"{width}x{height}","-r","24",
            "-i","-","-vf","scale=out_color_matrix=bt709:out_range=tv","-c:v","ffv1",
            "-pix_fmt",fmt,"-color_primaries","bt709","-color_trc","bt709","-colorspace","bt709",
            "-color_range","tv",str(path)],src.tobytes())
    y = ffmpeg(["-i",str(path),"-vf","extractplanes=y","-pix_fmt","gray","-f","rawvideo","-"])
    if len(y) != width*height:
        raise ValueError("Unexpected luma plane")
    return h.decoded(path,src.shape),y


def support(src,c,mask):
    peak = c.max(-1)
    low = src.max(-1) <= 165
    old = (peak > 165*257) & (peak < 250*257)
    new = weight(c)>0
    return {k:dict(risk=int((use & low).sum()),active=int((use & mask).sum()))
            for k,use in (("original",old),("continuous",new))}


def measure(job):
    info,row,_ = job
    storage = h.hdr_io.HDRStorage.from_dict(json.loads((h.MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    src,ref,_ = h.read_pair(row,4,storage)
    primary = h.primary(src,ref)
    if primary.sum()!=info["n"]:
        raise ValueError("Support mismatch")
    name = info["clip"]
    stored = h.decoded(h.FOLDER/(name+".sdr.mkv"),(9,720,1280,3))[4].copy()
    with TemporaryDirectory() as tmp:
        (a,y),(b,z) = [replay(src,Path(tmp)/(fmt+".mkv"),fmt) for fmt in FORMATS]
    same = np.array_equal(stored,a)
    paired = y == z
    print(name,same,paired,flush=True)
    return dict(clip=name,n=info["n"],matched=bool(same),equal_luma=paired,
                yuv420p=support(src,a,primary),yuv444p=support(src,b,primary))


def summary(rows):
    good = all(r["matched"] and r["equal_luma"] for r in rows)
    n = sum(r["n"] for r in rows)
    result = dict(verified=good,n=n)
    for gate in ("original","continuous"):
        group = {}
        for fmt in FORMATS:
            risk = sum(r[fmt][gate]["risk"] for r in rows)
            cover = sum(r[fmt][gate]["active"] for r in rows)/n
            group[fmt] = dict(risk=risk,coverage=cover,passed=good and risk==0 and cover>=.5)
        old = group["yuv420p"]["risk"]
        group["reduction"] = 1-group["yuv444p"]["risk"]/old if old and good else None
        group["majority"] = group["reduction"] is not None and group["reduction"]>=.9
        result[gate] = group
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    with ThreadPoolExecutor(max_workers=2) as pool:
        rows = list(pool.map(measure,h.jobs()))
    with args.out.open("x") as f:
        json.dump(dict(rows=rows,summary=summary(rows)),f,indent=2,allow_nan=False)
