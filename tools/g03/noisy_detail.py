"""G03 50. Isolate the response to weak detail on a noisy background."""
import argparse
import json
from pathlib import Path
import numpy as np
from coherent_trial import coherent
from protected_trial import correct


def measure(mode,noise=1,*,fmt="hlg",level=92):
    w,h = 128,96
    n = w*h
    rng = np.random.default_rng(50)
    settings = dict(wide=True,protect=coherent,spatial=mode,size=(w,h))
    def render(data):
        return correct(data,fmt,**settings)[0][:n].astype(np.int16)
    rows = []
    for kind in ("pulse","moving"):
        for side in (2,4,8,16):
            for amp in (1,2,5):
                dot = total = ghosts = 0
                for _ in range(12):
                    base = rng.integers(level-noise,level+noise+1,(5,n*3//2),dtype=np.uint16)
                    sample = base.copy()
                    for t,frame in enumerate(sample):
                        if kind=="pulse" and t!=2:
                            continue
                        x = 48+(t-2)*side
                        patch = frame[:n].reshape(h,w)[40:40+side,x:x+2*side]
                        patch[:,:side] += amp
                        patch[:,side:] -= amp
                    truth = sample[2,:n].astype(np.int16)-base[2,:n].astype(np.int16)
                    delta = render(sample)-render(base)
                    dot += int((truth*delta).sum())
                    total += int((truth*truth).sum())
                    ghosts += int(np.count_nonzero(delta[truth==0]))
                rows.append(dict(kind=kind,side=side,amp=amp,gain=dot/total,changed_background=ghosts))
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report",type=Path)
    args = parser.parse_args()
    results = {}
    for mode in (False,"broad"):
        for noise in (0,1):
            rows = measure(mode,noise)
            results[f"{mode}-{noise}"] = rows
            print(mode,noise,[round(float(np.mean([r["gain"] for r in rows if r["amp"]==a])),3)
                              for a in (1,2,5)],sum(r["changed_background"] for r in rows))
    with args.report.open("x") as stream:
        json.dump(results,stream,indent=2)
