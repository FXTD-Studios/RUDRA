"""Development-only G03 amendment 31. Longer support for deep HLG shadows."""
import argparse
import json
from pathlib import Path

from coherent_trial import preserve
from consensus_trial import run
from mixed_motion import check


def padded(frames,fmt):
    extended = [frames[0]]*2 + list(frames) + [frames[-1]]*2
    return preserve(extended,fmt)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    args = parser.parse_args()
    rows = check(padded)
    with (args.root/"proxy"/"deep31-motion.json").open("x") as stream:
        json.dump(rows,stream,indent=2)
    if any(row["changed"] or row["ghosts"] for row in rows):
        raise ValueError("Mixed motion lost")
    print("Mixed motion retained",sum(row["samples"] for row in rows),flush=True)
    run(args.root.resolve(),"hlg",preserve,"deep31",radius=4)
