"""V07b offline review tool for tagged Rec.709 development movies."""
import argparse
import json
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

from tools.h0.v07_cuts import a, distances, local
from tools.h0.check_partial_colour import CLI, invoke


def adaptive(x):
    starts = local(x)
    d = distances(x)
    skip = distances(x,2)
    for i, value in enumerate(d):
        if not 1/255 <= value < .04:
            continue
        around = np.r_[d[max(0,i-3):i],d[i+1:i+4]]
        if not around.size or value < 4*np.median(around):
            continue
        if i and skip[i-1] < value/2:
            continue
        if i < len(skip) and skip[i] < value/2:
            continue
        starts.append(i+1)
    return sorted(starts)


def shot_file(movie, starts, frames, destination, base=None):
    if not starts or starts[0]!=0 or sorted(set(starts))!=starts or starts[-1]>=frames:
        raise ValueError("Invalid shot starts")
    with TemporaryDirectory() as work:
        template = Path(work)/"base.json"
        opt = ["--base",base] if base else []
        proc = invoke([CLI,"conform",movie,"--detect",*opt,"--output",template])
        if proc.returncode:
            raise ValueError(proc.stderr)
        doc = json.loads(template.read_bytes())
    if doc["version"]!=1 or doc["shots"][-1]["last"] != frames-1:
        raise ValueError("Native frame count or format mismatch")
    doc["shots"] = [dict(first=i,last=j-1,name=f"sh{n*10:03}",keys=[],source="detected")
                    for n,(i,j) in enumerate(zip(starts,starts[1:]+[frames]),1)]
    with destination.open("x",encoding="utf8") as f:
        json.dump(doc,f,indent=2,allow_nan=False)


def propose(movie, destination, base=None):
    if destination.exists():
        raise FileExistsError(destination)
    stream = a.probe(movie)
    tags = a.colour_identity(stream,None,None)
    if tags["unknown"] or any(tags[k]["value"]!="rec709" for k in ("transfer","primaries")):
        raise ValueError("Only fully tagged Rec.709 inputs are supported")
    x = np.stack([a.cut_thumbnail(f,"rec709","rec709") for f in a.movie_frames(movie,stream)])
    # The weaker adaptive rule proposed a false boundary on the follow-up reel.
    starts = local(x)
    shot_file(movie,starts,len(x),destination,base)
    return starts


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("movie", type=Path)
    p.add_argument("destination", type=Path)
    p.add_argument("--base", type=Path)
    args = p.parse_args()
    print("Proposed shot starts for review",propose(args.movie,args.destination,args.base))
