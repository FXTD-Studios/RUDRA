"""Compare decoded Main 10 plane errors with the verified exact feed."""
import argparse
import json
import subprocess
from pathlib import Path

import numpy as np
from lossless_check import digest
from preencode import g
from reversal_trial import N, raw


def decode(movie,pixels=N):
    cmd = ["ffmpeg","-v","error","-xerror","-i",movie,"-fps_mode","passthrough",
           "-pix_fmt","yuv420p10le","-f","rawvideo","-"]
    with subprocess.Popen(cmd,stdout=subprocess.PIPE,env=g.b0.cli_env()) as proc:
        yield from raw(proc.stdout,pixels)
    if proc.returncode:
        raise RuntimeError(movie)


def squared(a,b,pixels=N):
    delta = a.astype(np.int32)-b
    return np.add.reduceat(delta*delta,[0,pixels,pixels+pixels//4],dtype=np.int64)


def run(root,fmt,extended=False,variants=None):
    key = "m480_hd"
    source = root/"proxy"/f"{key}.{fmt}_exact.mp4"
    if digest(source) != json.loads(source.with_suffix(".json").read_text())["digest"]:
        raise ValueError("Unexpected reference")
    labels = ("native","plain_tagged","crf4control25","consensus23","protected24")
    if extended:
        labels = ("native","plain_tagged","crf4control25","wide26","coherent28")
    if variants:
        labels = ("native","plain_tagged",*variants)
    paths = [root/f"{key}.{fmt}.mp4"]+[root/"proxy"/f"{key}.{fmt}_{l}.mp4" for l in labels[1:]]
    for path in [source,*paths]:
        g.validate_delivery(g.probe(path),key,fmt)
    sums = np.zeros((len(labels),3),np.int64)
    frames = 0
    for ref,*actual in zip(decode(source),*map(decode,paths),strict=True):
        for i,frame in enumerate(actual):
            sums[i] += squared(ref,frame)
        frames += 1
    if frames != 300:
        raise ValueError("Unexpected duration")
    errors = np.sqrt(sums/(frames*np.array([N,N//4,N//4])))
    report = dict(reference=source.name,frames=frames,planes=["Y","Cb","Cr"],
                  rmse=dict(zip(labels,errors.tolist())),sse=dict(zip(labels,sums.tolist())))
    suffix = "rmse28" if extended else "rmse25"
    if variants:
        suffix = "rmse-"+"-".join(variants)
        report["failures"] = {label: [plane for plane,err,cap in zip(report["planes"],errors[i],errors[:2].min(0)) if err>cap] for i,label in enumerate(labels) if i>=2}
    with (root/f"{key}.{fmt}.{suffix}.json").open("x") as stream:
        json.dump(report,stream,indent=2)
    print(fmt,errors.round(4),flush=True)


def variant(name):
    if not name.isascii() or not name.isalnum():
        raise argparse.ArgumentTypeError("Use an alphanumeric variant name")
    return name


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("--extended",action="store_true",help="Compare amendments 26 and 28")
    parser.add_argument("--hlg-variants",nargs="+",type=variant)
    args = parser.parse_args()
    if args.hlg_variants:
        run(args.root.resolve(),"hlg",variants=args.hlg_variants)
    else:
        for fmt in ("hlg","hdr10"):
            run(args.root.resolve(),fmt,args.extended)
