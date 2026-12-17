"""Reference sensitivity for the seven flagged mix2 development clips only."""
import argparse
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np

from tools.t3.fir_picture import b9, s10, master, sc, FOLDER, MANIFEST, hdr_io
from tools.t3.dev_ceiling import inputs
from pipeline import render_hdri_moves as moves

EVS = ("pu_-3ev", "pu_+3ev")


def scores(pred, truth, m):
    y = (truth.astype(float) @ s10.M709_2020.T.astype(float)) @ b9.W2020
    k = s10.fit(pred, y, m)
    if k is None:
        return None
    return {key: float(b9.pu_psnr(pred*k*gain, y*gain))
            for key, gain in zip(EVS, (.125, 8.))}


def summarize(arms, old):
    fits = {a: sum(v is not None for v in values) for a, values in arms.items()}
    averages = {a: {k: float(np.mean([v[k] for v in values if v is not None])) if fits[a] else None
                    for k in EVS} for a, values in arms.items()}
    for k in EVS:
        v = averages["stored"][k]
        if v != old[k] and (None in (v, old[k]) or abs(v-old[k]) > 1e-5):
            raise ValueError("Historical PU mismatch")
    if any(n != 9 for n in fits.values()):
        return dict(verdict="INCOMPLETE", fits=fits, means=averages)
    deltas = {a: {k: averages["float"][k]-averages[a][k] for k in EVS} for a in ("stored", "capped")}
    sensitive = any(abs(v) > .10 for v in deltas["stored"].values())
    return dict(verdict="FAIL" if sensitive else "PASS", fits=fits, means=averages, float_minus=deltas)


def measure(row, old, storage):
    name = sc.sd.name_of(row)
    meta = [json.loads((MANIFEST.parent/"meta"/(Path(p).stem+".json")).read_bytes())
            for p in row["hdr_frames"]]
    src = Path("G:/datasets/sources/genfill_v5/polyhaven") / Path(meta[0]["source"]).name
    pano = np.asarray(moves.read_exr(src), dtype=np.float32)[..., :3]
    light = master.decode_master(FOLDER/(name+".shipped.mkv"), 1280, 720)
    arms = {k: [] for k in ("stored", "float", "capped")}
    for md, tp, sp, frame in zip(meta, row["hdr_frames"], row["sdr_frames"], light, strict=True):
        if md["stem"] != Path(tp).stem or Path(sp).stem != md["stem"] or Path(md["source"]).name != src.name:
            raise ValueError("Source mismatch")
        pose = md["pose"]
        grid = moves.ray_grid(1280, 720, pose["hfov"])
        rot = moves.rotation(pose["yaw"], pose["pitch"], pose["roll"])
        full = np.maximum(moves.project(pano, grid, rot), 0.).astype(np.float32)
        encoded, stats = hdr_io.encode_hdr_u16(full, storage)
        raw, codes = (cv2.cvtColor(cv2.imread(p, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB) for p in (tp, sp))
        if (not np.isfinite(full).all() or not np.array_equal(encoded, raw)
                or stats["clipped_fraction"] != md["clipped_fraction"]
                or abs(stats["peak_nits"]/md["peak_nits"]-1) > .001):
            return dict(clip=name, verdict="FAIL", integrity_failure=md["stem"])
        pred = (frame/storage.diffuse_white_nits) @ b9.W2020
        m = codes.max(-1)/255.
        capped = np.minimum(full.astype(float), storage.ceiling_nits/storage.diffuse_white_nits)
        for key, ref in (("stored", hdr_io.decode_hdr_u16(raw, storage)), ("float", full), ("capped", capped)):
            arms[key].append(scores(pred, ref, m))
    return dict(clip=name, source_sha256=hashlib.sha256(src.read_bytes()).hexdigest(),
                **summarize(arms, old))


def run(out):
    audit = json.loads((sc.REPO/"reports/h0/g02_dev_ceiling.json").read_bytes())
    names = {r["clip"] for r in audit["rows"] if r["failed"]}
    rows = {sc.sd.name_of(r):r for r in inputs(MANIFEST)}
    if len(names) != 7 or not names <= rows.keys():
        raise ValueError("Unexpected flagged sample")
    old = {}
    for line in (FOLDER/"smoothing_check.jsonl").read_bytes().splitlines():
        if b"tears" not in line.lower():
            r = json.loads(line)
            if r["kind"] == "real" and r["variant"] == "shipped":
                old[r["clip"]] = r
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    with out.open("x") as f:
        for name in sorted(names):
            result = measure(rows[name], old[name], storage)
            print(json.dumps(result, allow_nan=False), file=f, flush=True)
            print(name, result["verdict"], flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out", type=Path)
    cv2.setNumThreads(1)
    run(parser.parse_args().out)
