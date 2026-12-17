"""Paired H10 contrasts and H9 gates. No candidate scoring on other data."""
import argparse
import json
from pathlib import Path

import numpy as np

from tools.h0.h10_aces import ARMS, prior
from tools.h0.h9_report import check, per_scene


def pair(values):
    values = np.asarray(values,dtype=float)
    draws = np.random.default_rng(20261216).choice(values,(20000,len(values))).mean(axis=1)
    return dict(mean=float(values.mean()),interval=np.percentile(draws,[2.5,97.5]).tolist())


def effects(rows):
    arms = {}
    for k in ("version","exposure","grade","metadata"):
        scenes = per_scene(rows,k)
        arms[k] = np.array([v["error"] for v in scenes.values()])
    v,e,g,m = arms.values()
    return dict(scenes=len(v),clips=len(rows),exposure=pair(((v-e)+(g-m))/2),
                grade=pair(((v-g)+(e-m))/2),exposure_alone=pair(v-e),grade_alone=pair(v-g),
                exposure_after_grade=pair(g-m),grade_after_exposure=pair(e-m),
                interaction=pair(e+g-v-m))


def motion(rows):
    result = {}
    for k in ("shipped","metadata","continuous"):
        d = {}
        for part in ("crossing","other"):
            subset = [r["partition"][k][part] for r in rows]
            d[part] = {key:sum(x[key] for x in subset) for key in ("n","tail")}
        total = d["crossing"]["tail"]+d["other"]["tail"]
        d["share"] = d["crossing"]["tail"]/total if total else None
        d["majority"] = d["share"] > .50 if total else None
        result[k] = d
    return result


def summarize(rows, old):
    if len(rows)!=20 or set(old)!={r["clip"] for r in rows}:
        raise ValueError("Missing or duplicate clips")
    merged = []
    for r in rows:
        original = old[r["clip"]]
        if any(r[k]!=original[k] for k in ("shipped","scene","look","cuts","n","sat")):
            raise ValueError("Mismatched H9 input")
        merged.append({**original,**r})
    groups = {}
    for name in ("pooled","aces1","aces2"):
        sub = [r for r in merged if name=="pooled" or r["look"]==name]
        graded = [r for r in sub if r["graded"]]
        groups[name] = dict(graded=len(graded),effects=effects(sub),
                            graded_only=effects(graded) if graded else None,motion=motion(sub),
                            checks={k:check(sub,k) for k in ARMS})
    return groups


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("data",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    result = summarize(list(map(json.loads,args.data.read_bytes().splitlines())),prior())
    with args.out.open("x") as f:
        json.dump(result,f,allow_nan=False,indent=2)
