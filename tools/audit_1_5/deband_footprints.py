"""Measure spatial debanding on protected pairs at their native resolution."""
import argparse
import json
from pathlib import Path

import numpy as np
from shadow_stages import decoded, classify


def mirror(x, n):
    m = x % (2*n)
    return np.minimum(m, 2*n-1-m)


def inspect(path, base):
    data = np.genfromtxt(path, names=True, delimiter=",")
    values = np.column_stack([data["protected_old"], data["protected_new"]])
    selected, _ = classify(values, data["reference_step"])
    t, r, c = [data[k][selected].astype(int) for k in ("frame", "row", "column")]
    rgb = decoded(base/(path.stem+".24.sdr.mkv"), (48,720,1280,3))
    # Each native 2x2 area footprint, plus the 11-pixel mirror border around it.
    rr = mirror((4*r//3)[:,None]+np.arange(-11,13), 720)
    cc = mirror((4*c//3)[:,None]+np.arange(-11,13), 1280)
    def patch(i):
        return rgb[i[:,None,None], rr[:,:,None], cc[:,None,:]].astype(np.float32)/257

    def analyze(x):
        center = x[:,11:13,11:13]
        mean = np.stack([x[:,i:i+23,j:j+23].mean((1,2), dtype=np.float64)
                         for i in range(2) for j in range(2)], axis=1).reshape(center.shape)
        delta = mean-center
        peak = np.minimum(center.max(-1, keepdims=True),1.)
        return center, mean, center + delta*np.maximum(1-np.abs(delta)/1.5,0)**2*peak**2*(3-2*peak)

    a, b = patch(t-1), patch(t)
    s, m, p = analyze(a)
    ss, mm, pp = analyze(b)
    np.testing.assert_array_equal(s,ss)
    peak = s.max((1,2,3))
    effect = np.abs(pp-p).max((1,2,3))
    return dict(clip=path.stem, pairs=len(t), peak_le_one=int((peak<=1).sum()),
                peak_le_two=int((peak<=2).sum()), peak_le_eight=int((peak<=8).sum()),
                max_peak=float(peak.max()), mean_changed=int((m!=mm).any((1,2,3)).sum()),
                blend_changed=int((effect>1e-7).sum()), median_max_delta=float(np.median(effect)),
                median_changed_neighbors=float(np.median((a!=b).any(-1).sum((1,2)))))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("--base",type=Path,default=Path("G:/datasets/g02_dev48_1_5"))
    args = parser.parse_args()
    results = [inspect(p,args.base) for p in sorted((args.root/"g02-protect").glob("*.csv"))]
    if sum(d["pairs"] for d in results)!=466:
        raise ValueError("Unexpected selection")
    print(results)
    (args.root/"deband-footprints.json").write_text(json.dumps(results,indent=2))
