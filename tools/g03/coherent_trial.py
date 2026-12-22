"""Protect small coherent changes even where both directions of motion meet."""
import argparse
import json
from pathlib import Path

import cv2
import numpy as np
from protected_trial import correct
from consensus_trial import run
from mixed_motion import check


def coherent(delta):
    # At every pixel, check all four 2x2 cells containing it. Use valid
    # cells only, so reflected padding cannot manufacture a matching block.
    h,w = delta.shape
    cell = delta[:-1,:-1]
    same = ((cell != 0) & (cell == delta[1:,:-1]) &
            (cell == delta[:-1,1:]) & (cell == delta[1:,1:]))
    result = np.zeros((h,w),np.bool_)
    for y in (0,1):
        for x in (0,1):
            result[y:y+h-1,x:x+w-1] |= same
    return result


def preserve(window,fmt,*,size=None):
    return correct(window,fmt,wide=True,protect=coherent,size=size)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("report",type=Path)
    args = parser.parse_args()
    rows = check(preserve)
    with args.report.open("x") as stream:
        json.dump(rows,stream,indent=2)
    if any(row["changed"] or row["ghosts"] for row in rows):
        raise ValueError("Mixed motion lost")
    print("Mixed motion retained",sum(row["samples"] for row in rows),flush=True)
    for fmt in ("hlg","hdr10"):
        run(args.root.resolve(),fmt,preserve,"coherent28")
