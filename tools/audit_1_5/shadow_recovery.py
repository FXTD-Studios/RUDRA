"""Check recovery of positive Y=16 detail beside steady light after a black crossing."""
import argparse
import json
from pathlib import Path

import numpy as np

from shadow_luma import BoundedHistory, LUT, correct, intermittent, neighbors


def step(kind, cut=False, moving=False, background=False, bounded=False, independent=False, immediate=False, settled=False, patch=False, code=257):
    rgb = np.zeros((48,3,3,3),np.uint16)
    y = np.full(rgb.shape[:-1],16,np.uint8)
    # Blue channel step at constant limited-range luma. Work in PQ16 for the
    # corresponding positive master, with an adjacent faint reference pixel.
    raw = np.zeros_like(rgb)
    rgb[:,1,0,2] = 257
    raw[:,1,0,2] = 200
    if background:
        # A separate persistent neutral pixel changes at the time of the event.
        y[8:,0,2] = 20
        rgb[8:,0,2] = 4*257
        raw[8:,0,2] = 800
    on = dict(rise=slice(8,None), fall=slice(None,8), blink=slice(8,9))[kind]
    rgb[on,1,1,2] = code
    raw[on,1,1,2] = 200
    black = raw.max(-1)==0
    cuts = [0,8] if cut else [0]
    result = raw.copy()
    history = BoundedHistory(immediate=immediate,settled=settled,patch=patch) if bounded else None
    state = None
    counts = dict(higher=0,lower=0)
    for i,frame in enumerate(result):
        if bounded:
            history.apply(frame,rgb,y,black,cuts,i)
            continue
        if not independent:
            intermittent(frame,rgb[i],y[i],neighbors(i,cuts,rgb,y,black),relative=counts,moving=moving)
        state = correct(frame,rgb[i],y[i],None if i in cuts else state,preserve_positive=True,mixed=True)
        if independent:
            intermittent(frame,rgb[i],y[i],neighbors(i,cuts,rgb,y,black),relative=counts,moving=True,subcode=True)
    np.testing.assert_array_equal(result.max(-1)==0,black)
    np.testing.assert_array_equal(result[:,1,0],raw[:,1,0])
    codes = result[:,1,1,2]
    base = raw[:,1,1,2]
    ratios = LUT[codes[base>0]]/LUT[200]
    error = np.abs(np.log2(ratios))
    return dict(kind=kind,cut=cut,codes=codes.tolist(),minimum_retained=float(ratios.min()),
                last_positive_retained=float(ratios[-1]),outside=int((error>.10).sum()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder",type=Path)
    parser.add_argument("--moving",action="store_true")
    parser.add_argument("--background",action="store_true")
    parser.add_argument("--independent",action="store_true")
    parser.add_argument("--bounded",action="store_true")
    parser.add_argument("--immediate",action="store_true")
    parser.add_argument("--settled",action="store_true")
    parser.add_argument("--patch",action="store_true")
    args = parser.parse_args()
    args.bounded = args.bounded or args.immediate or args.settled or args.patch
    rows = [step(k,c,args.moving,args.background,args.bounded,args.independent,immediate=args.immediate, settled=args.settled, patch=args.patch) for k in ("rise","fall","blink") for c in (False,True)]
    for row in rows:
        print(row["kind"], row["cut"], row["minimum_retained"], row["last_positive_retained"],row["outside"])
    filename = "background-steps.json" if args.background else "near-black-steps.json"
    (args.folder/filename).write_text(json.dumps(rows,indent=2))
