"""Paired fit decomposition for the registered AgX development pilot."""
import argparse
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np

from tools.t3 import agx_toe as toe
from tools.t3.fir_picture import b9, s10

REPORT = toe.sc.REPO/"reports/h0/g02_agx_toe.jsonl"


def inputs(root, need_agx=True):
    records = [json.loads(line) for line in REPORT.read_bytes().splitlines()]
    jobs = {n: row for n, row, _ in toe.selection()+toe.supported()}
    if {r["clip"] for r in records} != {toe.CLIP, "tif_rostock_arches_4k_0-8_1"} or len(records) != 2:
        raise ValueError("Incorrect pilot membership")
    storage = toe.hdr_io.HDRStorage.from_dict(json.loads(
        (toe.MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    def read(p):
        return cv2.cvtColor(cv2.imread(p, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB)
    for old in records:
        row = jobs[old["clip"]]
        d = root/old["clip"]
        src = d/"stored.mkv"
        if toe.screen.digest(src) != old["source"]:
            raise ValueError("Source changed")
        shape = (9, 720, 1280, 3)
        code = toe.decoded(src, shape)
        base = toe.screen.decode(d/f"stored_{toe.DEFAULT}.mkv", shape)
        other = toe.screen.decode(d/"stored_agx.mkv", shape) if need_agx else None
        if hashlib.sha256(base).hexdigest() != old["shipped"]["digest"]:
            raise ValueError("Changed baseline")
        sources = [read(p) for p in row["sdr_frames"]]
        refs = [toe.hdr_io.decode_hdr_u16(read(p), storage) for p in row["hdr_frames"]]
        yield old, code, base, other, sources, refs


def decomposition(shipped, fixed, refit):
    pixel = fixed-shipped
    fit = refit-fixed
    total = refit-shipped
    return dict(pixel=pixel, fit=fit, total=total,
                fit_driven=bool(total < -.10 and fit < total/2 and pixel >= -.10))


def frame_scores(a, b, ref, src, peak):
    x, y = [(frame/203) @ b9.W2020 for frame in (a,b)]
    truth = (ref.astype(float) @ s10.M709_2020.T.astype(float)) @ b9.W2020
    top = src.max(-1)
    ka, kb = [s10.fit(z, truth, top/255.) for z in (x,y)]
    if ka is None or kb is None:
        raise ValueError("Fit missing")
    changed = np.any(a != b, axis=-1)
    result = dict(gains=[ka,kb], changed=int(changed.sum()),
                  original_above=int((changed & (top >= 64)).sum()),
                  protected=int((changed & ((peak >= 128) | (peak == 0))).sum()))
    for ev, gain in (("pu_-3ev", .125), ("pu_+3ev", 8.)):
        t = b9.pu21(truth*gain)
        errors = [(b9.pu21(z*k*gain)-t)**2 for z,k in ((x,ka),(y,ka),(y,kb),(x,1.),(y,1.))]
        maximum = float(b9.pu21(np.array(b9._PU21_MAX)))
        mse = [float(err.mean()) for err in errors]
        if not all(np.isfinite(v) and v > 0 for v in mse):
            raise ValueError("Cannot decompose a perfect or nonfinite frame score")
        values = [float(10*np.log10(maximum**2/v)) for v in mse]
        delta = errors[1]-errors[0]
        if np.any(delta[~changed]):
            raise ValueError("Fixed gain changed unmodified pixels")
        parts = [float(delta[m].sum()/delta.size) for m in
                 (peak < 64, (peak >= 64) & (peak < 128), peak >= 128, ~changed)]
        result[ev] = dict(zip(("shipped","fixed","refit","raw_shipped","raw_candidate"),values))
        result[ev].update(dict(zip(("low","transition","high","unchanged"),parts)))
    return result


def audit(job):
    old, codes, base, other, sources, refs = job
    peaks = codes.max(-1)/257.
    new = np.stack([toe.requantize(a, toe.mix(a,b,p)) for a,b,p in zip(base,other,peaks,strict=True)])
    if hashlib.sha256(new).hexdigest() != old["candidate"]["digest"]:
        raise ValueError("Candidate changed")
    rows = [frame_scores(*args) for args in zip(base,new,refs,sources,peaks,strict=True)]
    if any(r["protected"] for r in rows):
        raise ValueError("Protected RGB changed")
    result = dict(clip=old["clip"], frames=rows, changed=sum(r["changed"] for r in rows),
                  original_above=sum(r["original_above"] for r in rows))
    for ev in ("pu_-3ev","pu_+3ev"):
        avg = {k:float(np.mean([r[ev][k] for r in rows])) for k in rows[0][ev]}
        if max(abs(avg["shipped"]-old["shipped"][ev]),abs(avg["refit"]-old["candidate"][ev])) > 1e-5:
            raise ValueError("Fitted scores changed")
        result[ev] = dict(**avg, **decomposition(avg["shipped"],avg["fixed"],avg["refit"]))
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    with args.out.open("x") as f:
        for data in inputs(args.root):
            result = audit(data)
            print(json.dumps(result, allow_nan=False), file=f, flush=True)
            print(result["clip"], flush=True)
            del data
