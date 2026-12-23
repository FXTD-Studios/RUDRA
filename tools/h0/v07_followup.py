"""Evaluate the V07b follow-up and generate a native shot file for review."""
import hashlib
import json
from pathlib import Path
import sys

from tools.h0.v07_cuts import evaluate, REG
from tools.h0.v07_review import adaptive, shot_file
from tools.h0.check_partial_colour import GRADE


def main(folder, work, report):
    work.mkdir()
    selection = json.loads((folder/"selection.json").read_bytes())
    lengths = json.loads((folder/"lengths.json").read_bytes())
    if list(selection)!=list(lengths) or list(lengths.values())!=[10,15,12,17,14]*4:
        raise ValueError("Invalid edit")
    for previous in ("tmp/validation_1217/camera2","tmp/v07_reel"):
        if selection.keys() & json.loads((Path(previous)/"selection.json").read_bytes()).keys():
            raise ValueError("Repeated scene")
    data = evaluate(folder,list(lengths.values()),work,candidate=adaptive)
    data["selection"] = selection
    data["plan"] = hashlib.sha256(REG.with_name("g09_v07b_1_5.json").read_bytes()).hexdigest()
    with report.open("x") as f:
        json.dump(data,f,indent=2,allow_nan=False)
    for k,r in data["results"].items():
        print(k,r["found"],r["missing"],r["extra"],r.get("parity"))
    shot_file(folder/"cuts.mp4",data["results"]["adaptive"]["starts"],data["frames"],work/"review.json",GRADE)


if __name__ == "__main__":
    main(*map(Path,sys.argv[1:]))
