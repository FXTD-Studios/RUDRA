"""Reproject the original Modern Buildings Night dev reference without a storage ceiling."""
import argparse
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np

from tools.t3.fir_picture import supported, MANIFEST, hdr_io
from pipeline import render_hdri_moves as moves


def replay(out):
    name = "tif_modern_buildings_night_4k_1000-1008_1"
    row = next(r for n, r, _ in supported() if n == name)
    src = Path("G:/datasets/sources/genfill_v5/polyhaven/modern_buildings_night_4k.exr")
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    if storage.diffuse_white_nits != 203 or len(row["hdr_frames"]) != 9:
        raise ValueError("Unexpected source configuration")
    pano = np.asarray(moves.read_exr(src), dtype=np.float32)[..., :3]
    out.mkdir()
    frames = []
    for i, p in enumerate(row["hdr_frames"]):
        md = json.loads((MANIFEST.parent/"meta"/(Path(p).stem+".json")).read_bytes())
        if (Path(md["source"]).name, md["clip"], md["frame"], md["stem"]) != (src.name, 1, i, Path(p).stem):
            raise ValueError(p)
        pose = md["pose"]
        grid = moves.ray_grid(1280, 720, pose["hfov"])
        rot = moves.rotation(pose["yaw"], pose["pitch"], pose["roll"])
        linear = np.maximum(moves.project(pano, grid, rot), 0.).astype(np.float32)
        if not np.isfinite(linear).all():
            raise ValueError("Nonfinite source")
        code, stats = hdr_io.encode_hdr_u16(linear, storage)
        stored = cv2.cvtColor(cv2.imread(p, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB)
        diff = np.abs(code.astype(np.int32)-stored)
        exact = float(np.mean(diff == 0))
        maximum = int(diff.max())
        peak_error = abs(stats["peak_nits"]/md["peak_nits"]-1)
        fraction = stats["clipped_fraction"]
        passed = (maximum <= 1 and exact >= .999 and peak_error <= .001 and fraction == md["clipped_fraction"])
        path = out/(md["stem"]+".npy")
        np.save(path, linear, allow_pickle=False)
        frames.append(dict(file=path.name, sha256=hashlib.sha256(path.read_bytes()).hexdigest(),
                           exact=exact, max_code_error=maximum, relative_peak_error=peak_error,
                           fraction_above_ceiling=fraction, passed=bool(passed)))
    result = dict(clip=name, source_sha256=hashlib.sha256(src.read_bytes()).hexdigest(),
                  frames=frames, passed=all(r["passed"] for r in frames))
    (out/"result.json").write_text(json.dumps(result, indent=2, allow_nan=False))
    print(result["passed"], min(r["exact"] for r in frames), max(r["max_code_error"] for r in frames))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out", type=Path)
    replay(parser.parse_args().out)
