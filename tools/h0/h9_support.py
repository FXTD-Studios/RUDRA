"""Count independent highlight support without reading any candidate output."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import cv2
import numpy as np

from tools.t3.fir_picture import MANIFEST, inputs, hdr_io, sc, b9, s10


def read_pair(row, i, storage):
    sp, tp = (Path(row[k][i]) for k in ("sdr_frames","hdr_frames"))
    md = json.loads((MANIFEST.parent/"meta"/(tp.stem+".json")).read_bytes())
    if (sp.stem != tp.stem or md["stem"] != tp.stem or md["frame"] != i
            or md["clip"]*1000+i != row["frame_numbers"][i]):
        raise ValueError(tp)
    src, raw = (cv2.cvtColor(cv2.imread(str(p),cv2.IMREAD_UNCHANGED),cv2.COLOR_BGR2RGB) for p in (sp,tp))
    if src.dtype != np.uint8 or raw.dtype != np.uint16 or src.shape != raw.shape or src.shape != (720,1280,3):
        raise ValueError("Wrong input format")
    ref = hdr_io.decode_hdr_u16(raw,storage).astype(float) @ s10.M709_2020.T.astype(float)*203
    return src, ref, md


def primary(src, ref):
    y = ref @ b9.W2020
    return (y>=203) & (y<=1000) & (src.max(-1)<250)


def count():
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    audit = json.loads((sc.REPO/"reports/h0/g02_dev_ceiling.json").read_bytes())
    flags = {r["clip"]: r["failed"] for r in audit["rows"]}
    rows = list(inputs(MANIFEST))
    if (storage.diffuse_white_nits != 203 or len(rows) != 86 or len(flags) != 86
            or set(flags) != {sc.sd.name_of(r) for r in rows}):
        raise ValueError("Development membership changed")

    def one(row):
        name = sc.sd.name_of(row)
        src, ref, meta = read_pair(row,4,storage)
        region = primary(src,ref)
        sat = region & (np.ptp(ref,axis=-1)>=.2*ref.max(-1))
        return dict(clip=name,scene=row["scene_id"],look=meta["sdr_render"]["path"],
                    n=int(region.sum()),sat=int(sat.sum()),clipped=flags[name],
                    eligible=bool(region.sum()>=50 and not flags[name]))
    with ThreadPoolExecutor(max_workers=5) as pool:
        results = list(pool.map(one,rows))
    scenes = {r["scene"] for r in results if r["eligible"]}
    return dict(rows=results, scenes=len(scenes), supported=len(scenes)>=8)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    report = count()
    with args.out.open("x") as f:
        json.dump(report,f,indent=2)
    print(report["scenes"])
