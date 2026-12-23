"""Verify the explicit EDL fallback for the G09 camera reel."""
import hashlib
import json
from pathlib import Path
import sys

from tools.h0.check_partial_colour import CLI, invoke


def tc(frame, hour=0):
    return f"{hour:02}:00:{frame//24:02}:{frame%24:02}"


def check(root, record):
    src = root / "cuts.mp4"
    if hashlib.sha256(src.read_bytes()).hexdigest() != record["movie_sha256"]:
        raise ValueError("Different input")
    edl, out = root/"known.edl", root/"known.json"
    starts = record["expected"]
    ends = starts[1:]+[record["frames"]]
    with edl.open("x") as stream:
        print("TITLE: G09\nFCM: NON-DROP FRAME", file=stream)
        for i,(first,end) in enumerate(zip(starts,ends)):
            print(f"{i+1:03} R{i+1:02} V C {tc(0)} {tc(end-first)} {tc(first,1)} {tc(end,1)}",file=stream)
    proc = invoke([CLI,"conform",src,"--edl",edl,"--output",out])
    if proc.returncode:
        raise ValueError(proc.stderr)
    shots = json.loads(out.read_bytes())["shots"]
    actual = [[s["first"],s["last"]] for s in shots]
    expected = [[x,y-1] for x,y in zip(starts,ends)]
    return dict(movie_sha256=record["movie_sha256"],edl=edl.read_text(),native=actual,
                exact=actual==expected and actual[-1][-1]==record["frames"]-1)


if __name__ == "__main__":
    result = check(Path(sys.argv[1]).resolve(), json.loads(Path(sys.argv[2]).read_bytes()))
    with Path(sys.argv[3]).open("x") as f:
        json.dump(result,f,indent=2)
    print(result["native"], result["exact"])
    sys.exit(0 if result["exact"] else 1)
