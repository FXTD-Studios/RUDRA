"""V07 offline cut evaluation. Labels are used only for scoring."""
import hashlib
import json
from pathlib import Path
import sys

import numpy as np

from rudra.qa import input_analysis as a
from tools.h0.check_partial_colour import CLI, invoke

REG = Path("configs/experiments/g09_v07_1_5.json")


def distances(x, gap=1):
    return np.abs(x[gap:] - x[:-gap]).mean(axis=(1, 2, 3))


def local(x):
    d = distances(x)
    flash = (d[:-1] >= .04) & (d[1:] >= .04) & (distances(x, 2) < .04)
    skip = np.zeros(len(d), bool)
    skip[:-1] |= flash
    skip[1:] |= flash
    starts = [0]
    for i, score in enumerate(d):
        around = np.r_[d[max(0,i-3):i], d[i+1:i+4]]
        floor = 2 * np.median(around) if around.size else 0.
        if not skip[i] and score >= max(.04, floor):
            starts.append(i+1)
    return starts


def score(starts, truth):
    if not starts or starts[0] != 0 or starts != sorted(set(starts)):
        raise ValueError("Invalid shot starts")
    return dict(starts=starts, found=len(set(starts)&set(truth))-1,
                missing=sorted(set(truth)-set(starts)), extra=sorted(set(starts)-set(truth)),
                exact=starts == truth)


def evaluate(folder, lengths, target, *, candidate=None):
    movie = folder/"cuts.mp4"
    stream = a.probe(movie)
    tags = a.colour_identity(stream,None,None)
    if tags["unknown"] or any(tags[k]["value"]!="rec709" for k in ("transfer","primaries")):
        raise ValueError(tags)
    x = np.stack([a.cut_thumbnail(f,"rec709","rec709") for f in a.movie_frames(movie,stream)])
    if len(x) != sum(lengths) or not np.isfinite(x).all():
        raise ValueError("Decode")
    truth = np.cumsum([0]+lengths[:-1]).tolist()
    d = distances(x)
    is_join = np.isin(np.arange(1,len(x)),truth)
    results = {}
    for name, threshold in (("default",.15),("sensitive",.04)):
        out = target/(name+".json")
        opts = [] if name=="default" else ["--threshold",str(threshold)]
        proc = invoke([CLI,"conform",movie,"--detect",*opts,"--output",out])
        if proc.returncode:
            raise ValueError(proc.stderr)
        shots = json.loads(out.read_bytes())["shots"]
        ranges = [[s["first"],s["last"]] for s in shots]
        starts = [0]+(np.flatnonzero(d>=threshold)+1).tolist()
        expected = [[i,j-1] for i,j in zip(starts,starts[1:]+[len(x)])]
        results[name] = dict(score([s[0] for s in ranges],truth), parity=ranges==expected,
                             python=starts, native=ranges)
    results["local"] = score(local(x),truth)
    if candidate is not None:
        results["adaptive"] = score(candidate(x),truth)
    return dict(sha256=hashlib.sha256(movie.read_bytes()).hexdigest(),frames=len(x),
                truth=truth,within_max=float(d[~is_join].max()),cut_min=float(d[is_join].min()),
                scores=d.tolist(),results=results)


def main(work, path):
    work.mkdir()
    data = dict(plan=hashlib.sha256(REG.read_bytes()).hexdigest(),
                binary=hashlib.sha256(CLI.read_bytes()).hexdigest())
    held = Path("tmp/v07_reel")
    lengths = json.loads((held/"lengths.json").read_bytes())
    data["selection"] = json.loads((held/"selection.json").read_bytes())
    if list(lengths) != list(data["selection"]) or list(lengths.values()) != [10,15,12,17,14]*4:
        raise ValueError("Selection mismatch")
    for name, folder, durations in (("original",Path("tmp/validation_1217/camera2"),[8]*16),
                                    ("separate",held,list(lengths.values()))):
        target = work/name
        target.mkdir()
        result = evaluate(folder,durations,target)
        if name=="original" and result["sha256"] != json.loads(Path(
                "reports/h0/validation_1217/camera.json").read_bytes())["movie_sha256"]:
            raise ValueError("Changed original")
        data[name] = result
        print(name,result["within_max"],result["cut_min"],flush=True)
        for key,r in result["results"].items():
            print(key,r["found"],r["missing"],r["extra"],r.get("parity"),flush=True)
    with path.open("x") as out:
        json.dump(data,out,indent=2,allow_nan=False)


if __name__ == "__main__":
    main(*map(Path,sys.argv[1:]))
