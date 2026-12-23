"""Check adjacent positive/negative shadow pulses and moving detail pre-encode."""
import argparse
import json
from pathlib import Path

import numpy as np
import protected_trial as p


def fixture(kind, size, delta):
    frames = [np.full(p.N*3//2,92,np.uint16) for _ in range(5)]
    for t,data in enumerate(frames):
        y = data[:p.N].reshape(p.H,p.W)
        x = 120 + t*size if kind == "moving" else 120
        if kind == "moving" or t == 2:
            y[120:120+size,x:x+size] += delta
            y[120:120+size,x+size:x+size*2] -= delta
    return frames


def check(func):
    rows = []
    for fmt in ("hlg","hdr10"):
        for kind in ("pulse","moving"):
            for size in (2,4,8,16):
                for delta in (1,2,5):
                    frames = fixture(kind,size,delta)
                    out,_ = func(frames,fmt)
                    target = frames[2][:p.N]
                    y = out[:p.N]
                    signal = target != 92
                    rows.append(dict(fmt=fmt,kind=kind,size=size,delta=delta,
                                     samples=int(signal.sum()), lost=int(np.count_nonzero(signal & (y==92))),
                                     changed=int(np.count_nonzero(signal & (y!=target))),
                                     ghosts=int(np.count_nonzero(~signal & (y!=92)))))
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    report = {}
    for func in (p.correct,p.wider):
        rows = check(func)
        report[func.__name__] = rows
        print(func.__name__,{k:sum(r[k] for r in rows) for k in ("samples","lost","changed","ghosts")},flush=True)
    with args.out.open("x") as f:
        json.dump(report,f,indent=2)
