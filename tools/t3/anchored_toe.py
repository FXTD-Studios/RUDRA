"""Development-only, single-master toe anchored at decoded code 40."""
import argparse
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np

from tools.t3.fit_audit import inputs, frame_scores, toe
from tools.t3.shadow_fir import ShadowHistory


def lift(rgb, peak):
    out = rgb.copy()
    m = (peak > 0) & (peak < 40)
    out[m] *= np.exp2(np.minimum(2., 1.4*np.log2(40/peak[m])))[:, None]
    return out


def correct(rgb, codes, history, cut):
    peak = codes.max(-1)/257.
    out = history.apply(lift(rgb, peak), codes, cut)
    safe = (peak >= 40) | (peak == 0)
    out[safe] = rgb[safe]
    return toe.requantize(rgb, out)


def control():
    peak = np.arange(65536, dtype=float).reshape(256,256)/257.
    rgb = np.repeat(((peak/255)**2.4*203)[...,None], 3, axis=2)
    out = lift(rgb, peak)
    return bool(np.all(np.diff(out.reshape(-1,3), axis=0) >= 0) and
                np.array_equal(rgb[peak >= 40], out[peak >= 40]))


def evaluate(data, transform=correct, extra_metrics=None):
    old, codes, base, _, sources, refs = data
    a = old["shipped"]
    hist = ShadowHistory()
    cuts = a["native_cuts"]
    new = np.stack([transform(x,c,hist,i in cuts) for i,(x,c) in enumerate(zip(base,codes,strict=True))])
    peaks = codes.max(-1)/257.
    touched = np.any(base != new, axis=-1)
    protected = int((touched & ((peaks >= 40) | (peaks == 0))).sum())
    fit_overlap = sum(int((t & (src.max(-1) >= 40)).sum()) for t,src in zip(touched,sources,strict=True))
    b = toe.metrics(new, refs, sources, cuts, hashlib.sha256(new).hexdigest())
    if extra_metrics is not None:
        b.update(extra_metrics(base, new, touched))
    b["drops"] = toe.drops(peaks, new @ toe.sc.W2020)
    checks = toe.compare(a,b)
    fail = checks["failed"]
    if set(b["drops"])-set(a["drops"]):
        fail.append("reversals")
    if any(v["pairs"] != b["bands"][k]["pairs"] for k,v in a["bands"].items()):
        fail.append("coverage")
    scores = [frame_scores(*r) for r in zip(base,new,refs,sources,peaks,strict=True)]
    above = sum(r["original_above"] for r in scores)
    if protected or above:
        fail.append("protection")
    delta = {}
    for ev in ("pu_-3ev","pu_+3ev"):
        mean = {k:float(np.mean([r[ev][k] for r in scores])) for k in scores[0][ev]}
        if max(abs(mean["shipped"]-a[ev]), abs(mean["refit"]-b[ev])) > 1e-5:
            raise ValueError("Score mismatch")
        delta[ev] = dict(fitted=mean["refit"]-mean["shipped"], fixed=mean["fixed"]-mean["shipped"],
                         raw=mean["raw_candidate"]-mean["raw_shipped"])
        for k in ("fixed","raw"):
            if delta[ev][k] < -.1:
                fail.append(ev+"_"+k)
    checks["passed"] = not (fail or checks["missing"])
    return dict(clip=old["clip"], shipped=a, candidate=b, changed=int(touched.sum()),
                protected_changes=protected, original_ge40=fit_overlap, original_ge64=above,
                delta=delta, **checks)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    if not control():
        raise ValueError("Ramp control failed")
    with args.out.open("x") as f:
        for job in inputs(args.root, need_agx=False):
            result = evaluate(job)
            print(json.dumps(result, allow_nan=False), file=f, flush=True)
            print(result["clip"], result["failed"], flush=True)
            del job
