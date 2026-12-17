"""Synthetic identifiability controls for the H11 middle-grey assumption."""
import argparse
import hashlib
import json
from pathlib import Path

import numpy as np

from tools.h0.h11_shot import blind_ev, h


def control(path,tables):
    ramp = (.18*np.exp2(np.linspace(-1.5,1.5,128))).astype(np.float32)
    rgb = np.broadcast_to(ramp[None,:,None],(64,128,3)).copy()
    seen, estimates, rows = {}, {}, []
    for scene in (-1,0,1):
        for ev in (-1,0,1):
            src = rgb*np.float32(2.**scene)
            recipe = dict(path=path,render_ev=ev)
            encoded = h.sdr_paths.render_codes(src,recipe)
            code = np.rint(encoded*65535.).astype(np.uint16)
            estimate,n = blind_ev(np.broadcast_to(code,(9,*code.shape)),tables)
            digest = hashlib.sha256(code).hexdigest()
            if n!=9 or estimate is None:
                raise ValueError("Insufficient chart support")
            if seen.setdefault(scene+ev,(digest,estimate))!=(digest,estimate):
                raise ValueError("Non-equivalent SDR control")
            estimates[scene,ev] = estimate
            rows.append(dict(scene=scene,render_ev=ev,estimate=estimate,sha256=digest))
    center = estimates[0,0]
    steps = [estimates[0,i]-center for i in (-1,1)]
    drift = [estimates[i,0]-center for i in (-1,1)]
    return dict(rows=rows,distinct_codes=len({v[0] for v in seen.values()}),
                steps=steps,drift=drift,tracks=all(abs(x-i)<=.1 for x,i in zip(steps,(-1,1))),
                invariant=all(abs(x)<=.1 for x in drift))


if __name__=="__main__":
    import PyOpenColorIO as ocio
    if ocio.__version__!="2.6.0":
        raise ValueError("Use OCIO 2.6")
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    paths = ("aces1","aces2")
    tables = [h.inverse(dict(path=k,render_ev=0.)) for k in paths]
    results = {path:control(path,tables) for path in paths}
    with args.out.open("x") as out:
        json.dump(results,out,indent=2,allow_nan=False)
    for k,v in results.items():
        print(k,{a:b for a,b in v.items() if a!="rows"})
