"""Supplemental absolute PU21 audit for pairs without a midtone fit.

Keep the registered score missing. Compare all pixels in physical nits and
report whether the two deliveries are identical at each measured frame rate.
"""
import argparse
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np
from shadow_phase_b import MANIFEST, dev
from pipeline import hdr_io
import step9_baselines as b9
import step10_baselines as s10


def compare(row, result, folder, storage):
    name = dev.b0.clip_name(row)
    if name != result["clip"] or len(row["hdr_frames"]) != 48:
        raise ValueError("Unexpected development row")
    base = f"{name}.{result['fps']}"
    hashes = json.loads((folder/(base+".identity.json")).read_text())
    for variant in ("shipped","patch"):
        raw = dev.decode_codes(folder/f"{base}.{variant}.master.mkv",1280,720)
        if raw.shape != (48,720,1280,3) or raw.dtype != np.uint16:
            raise ValueError("Unexpected RGB16 format")
        if hashlib.sha256(memoryview(raw).cast("B")).hexdigest() != hashes[variant]:
            raise ValueError("Decoded master changed")
        if variant == "shipped":
            ref = raw
        else:
            np.testing.assert_array_equal(ref, raw)
    del raw
    values = []
    mid = []
    for frame,sp,tp in zip(ref,row["sdr_frames"],row["hdr_frames"],strict=True):
        sdr = cv2.imread(sp,cv2.IMREAD_UNCHANGED)
        hdr = cv2.imread(tp,cv2.IMREAD_UNCHANGED)
        if (sdr.dtype != np.uint8 or hdr.dtype != np.uint16 or
                sdr.shape[:2] != frame.shape[:2] or hdr.shape != frame.shape):
            raise ValueError("Unexpected reference format")
        codes = sdr[:,:,:3].max(-1)
        truth = hdr_io.decode_hdr_u16(cv2.cvtColor(hdr,cv2.COLOR_BGR2RGB),storage)
        ty = (truth.astype(np.float64) @ s10.M709_2020.T.astype(np.float64)) @ b9.W2020
        py = dev.b0.pq_to_nits(frame.astype(np.float64)/65535.) @ b9.W2020
        mid.append(int(((codes>=b9.MID[0]) & (codes<=b9.MID[1]) & (py>0) & (ty>0)).sum()))
        if s10.fit(py/storage.diffuse_white_nits,ty,codes/255.) is not None:
            raise ValueError("Unexpected fit. Recheck the missing score")
        values.append([float(b9.pu_psnr(py*2**ev,ty*storage.diffuse_white_nits*2**ev)) for ev in b9.EVS])
    if not np.isfinite(values).all():
        raise ValueError("Nonfinite absolute score")
    return dict(clip=name,fps=result["fps"],frames=len(values),max_fit_samples=max(mid),
                absolute_pu_db_both=np.mean(values,axis=0).tolist(),rgb_sha256=hashes["patch"],
                identical=True,original_pu=None)


def main(folder, output):
    cv2.setNumThreads(1)
    rows = {dev.b0.clip_name(r):r for r in dev.all_clips(MANIFEST)}
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_text())["storage"])
    results = []
    for path in sorted(folder.glob("*.identity.json")):
        result = json.loads(path.with_name(path.name.replace(".identity.",".result.")).read_text())
        if set(result["failures"]) != {"missing_pu_-3ev","missing_pu_+3ev"}:
            raise ValueError("Not an isolated missing PU pair")
        record = compare(rows[result["clip"]],result,folder,storage)
        results.append(record)
        print(record["clip"],record["fps"],record["max_fit_samples"],record["absolute_pu_db_both"],flush=True)
    if not results:
        raise ValueError("No identity records")
    with output.open("x",encoding="utf8") as stream:
        json.dump(dict(supplemental_only=True,exposures=b9.EVS,results=results),stream,indent=2)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder",type=Path)
    parser.add_argument("output",type=Path)
    args = parser.parse_args()
    main(args.folder,args.output)
