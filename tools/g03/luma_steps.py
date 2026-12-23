"""Locate delivery flicker in original Y samples and their neighbourhoods."""
import argparse
import json
from pathlib import Path
import subprocess

import cv2
import numpy as np
from preencode import g, sample_masks
from lossless_check import digest


def luma(path):
    cmd = ["ffmpeg","-v","error","-xerror","-i",path,"-vf","extractplanes=y",
           "-fps_mode","passthrough","-f","rawvideo","-"]
    with subprocess.Popen(cmd, stdout=subprocess.PIPE,env=g.b0.cli_env()) as proc:
        for _ in range(300):
            buf = proc.stdout.read(1920*1080*2)
            yield np.frombuffer(buf,"<u2").reshape(1080,1920).astype(np.int16)
        if proc.stdout.read(1) or proc.wait():
            raise ValueError("Unexpected luma stream")


def run(root, fmt, masks):
    key = "m480_hd"
    feed, output = [root/"proxy"/f"{key}.{fmt}_{name}.mp4" for name in ("exact","plain_tagged")]
    for path in (feed,output):
        g.validate_delivery(g.probe(path),key,fmt)
    if digest(feed) != json.loads(feed.with_suffix(".json").read_text())["digest"]:
        raise ValueError("Reference changed")
    base = json.loads((root/f"{key}.{fmt}_plain_tagged.bands.json").read_text())
    vf = "scale=in_color_matrix=bt2020:in_range=tv:out_range=full"
    rgb = g.frames(output,1920,1080,vf)
    hist = {k:np.zeros((2,9),np.int64) for k in ("source","decoded","neighbourhood","gradient","residual")}
    frame_eligible = []
    for i,(x,y,c) in enumerate(zip(luma(feed),luma(output),rgb,strict=True)):
        if i:
            idx = masks[i-1]
            def log(frame):
                light = g.to_nits(frame.reshape(-1,3)[idx],"hlg" if fmt=="hlg" else "pq")
                return np.log2(np.maximum(light,g.FLOOR))
            bad = abs(log(c)-log(pc)) > g.LIMIT
            frame_eligible.append([i,len(idx),int(bad.sum())])
            dx = x-px
            dy = y-py
            values = dict(source=dx,decoded=dy,residual=dy-dx,
                          neighbourhood=cv2.dilate(abs(dx),None),
                          gradient=cv2.dilate(x,None)-cv2.erode(x,None))
            for key2,a in values.items():
                bins = np.minimum(abs(a.ravel()[idx]),8)
                hist[key2][0] += np.bincount(bins,minlength=9)
                hist[key2][1] += np.bincount(bins[bad],minlength=9)
        px,py,pc = x,y,c
    if frame_eligible != base["frames"]:
        raise ValueError("Scoring masks or threshold crossings changed")
    data = {k:v.tolist() for k,v in hist.items()}
    result = dict(columns="absolute codes 0 to 7, then 8 or greater",rows=["eligible","over"],hist=data)
    (root/f"{key}.{fmt}.luma_steps.json").write_text(json.dumps(result,indent=2))
    print(fmt,{k:v[1] for k,v in data.items()},flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    master = args.root/"m480_hd.master.mkv"
    g.validate_native(master,"m480_hd","master")
    masks = sample_masks(master)
    for fmt in ("hlg","hdr10"):
        run(args.root,fmt,masks)
