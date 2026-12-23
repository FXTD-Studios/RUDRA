"""White Studio matched input controls. See g02_shadow_factor_1_5.json."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import shutil

import cv2
import numpy as np

from tools.t3.shadow_scale import CLIP, sc, selection, MANIFEST, FOLDER, srgb, hdr_io, sdr_paths
from tools.t3.shadow_alignment import centered, shifts, damage
from tools.t3.fir_picture import QaMeter, Encoding, load_config, stats, b9, s10
from tools.h0 import dev_screen as screen

DEFAULT = "bt1886_shoulder"
ARMS = ("stored", "clean", "replay", "clean709")
REG = sc.REPO/"configs/experiments/g02_shadow_factor_1_5.json"


def rec709(x):
    return np.where(x < .018, 4.5*x, 1.099*x**.45-.099)


def prepare(out, row, truth, sources):
    out.mkdir()
    d = out/"pilot"
    d.mkdir()
    shutil.copyfile(FOLDER/(CLIP+".sdr.mkv"), d/"stored.mkv")
    for curve in (DEFAULT, "agx"):
        screen.dump(out/(curve+".json"), dict(analytic=True, source_curve=curve))
    paths = {a: [] for a in ARMS[1:]}
    for i, (sp, linear, src) in enumerate(zip(row["sdr_frames"], truth, sources, strict=True)):
        md = json.loads((MANIFEST.parent/"meta"/(Path(sp).stem+".json")).read_bytes())
        recipe = md["sdr_render"]
        if (md["frame"], md["pose"]["ev"], recipe["oetf"], recipe["path"]) != (i, 0, "srgb", "agx"):
            raise ValueError(sp)
        raw = sdr_paths.render_codes(linear, recipe)
        clean = np.rint(raw*255).astype(np.uint8)
        replay = damage.apply_damage(clean, recipe["damage"])
        if not centered(shifts(replay, src)):
            raise ValueError("Codec replay misaligned")
        video = np.rint(np.clip(rec709(srgb(raw.astype(float))), 0, 1)*255).astype(np.uint8)
        for arm, img in zip(ARMS[1:], (clean, replay, video), strict=True):
            path = d/f"{arm}_{i}.png"
            if not cv2.imwrite(str(path), img[..., ::-1]):
                raise IOError(path)
            paths[arm].append(str(path))
    for arm, frames in paths.items():
        sc.sd.sdr_movie(d, dict(clip_id=arm, sdr_frames=frames)).rename(d/(arm+".mkv"))
    screen.dump(out/"sources.json", {a: screen.digest(d/(a+".mkv")) for a in ARMS})


def score(out, arm, curve, truth, sources):
    d = out/"pilot"
    movie = d/f"{arm}_{curve}.mkv"
    meta = json.loads(movie.with_suffix(".part.mkv.json").read_bytes())
    if (meta["temporal_smoothing"], meta["mastering_peak_nits"], meta["timing"]["frames"],
            meta["source_curve"], float(meta["timing"]["fps"])) != (.25, 1000, 9, curve, 24):
        raise ValueError("Incorrect render settings")
    rgb = screen.decode(movie, (9, 720, 1280, 3))
    if arm == "stored" and curve == DEFAULT:
        if not np.array_equal(rgb, screen.decode(FOLDER/(CLIP+".shipped.mkv"), rgb.shape)):
            raise ValueError("Historical master changed")
    return metrics(rgb, truth, sources, meta["scene_cuts"], screen.digest(movie), 1064585)


def metrics(rgb, truth, sources, cuts, digest, expected=None):
    cfg = load_config(None)
    meter = QaMeter(Encoding("rec2020", 1., "display"), cfg, None, None)
    errors, scores = [], []
    for i, (frame, src, ref) in enumerate(zip(rgb, sources, truth, strict=True)):
        meter.add(frame.astype(np.float32), frame_number=i, source_codes=src)
        top = src.max(-1)
        mask = (top > 0) & (top < 64)
        y = frame @ sc.W2020
        target = ref.astype(float) @ sc.W709 * 203
        errors.append(np.log2(np.maximum(y[mask], .005))-np.log2(np.maximum(target[mask], .005)))
        py = (frame/203) @ b9.W2020
        ty = (ref.astype(float) @ s10.M709_2020.T.astype(float)) @ b9.W2020
        m = top/255.
        k = s10.fit(py, ty, m)
        if k is not None:
            scores.append(b9.score(py*k, ty, m))
    err = np.concatenate(errors)
    if expected is not None and len(err) != expected:
        raise ValueError("Mask changed")
    result = dict(mae=float(abs(err).mean()), signed=float(err.mean()), samples=len(err),
                  trail=sc.trail_p95(rgb/203, [x.astype(float) for x in truth], sources),
                  bands={k: stats(h, cfg) for k,h in meter.bands.items()}, cuts=meter.cuts,
                  native_cuts=cuts, fits=len(scores), digest=digest)
    for k in ("pu_-3ev", "pu_+3ev"):
        result[k] = float(np.mean([s[k] for s in scores])) if scores else None
    return result


def compare(a, b):
    failed, missing = [], []
    if b["mae"] > .8*a["mae"]:
        failed.append("level")
    if b["cuts"] != a["cuts"] or b["native_cuts"] != a["native_cuts"]:
        failed.append("cuts")
    if min(a["fits"], b["fits"]) != 9:
        missing.append("fits")
    for key, limit, sign in (("trail", .02, 1), ("pu_-3ev", .10, -1), ("pu_+3ev", .10, -1)):
        if None in (a[key], b[key]):
            missing.append(key)
        elif sign*(b[key]-a[key]) > limit:
            failed.append(key)
    for k, v in b["bands"].items():
        if v["result"] == "FAIL" and (k == "shadows" or a["bands"][k]["result"] != "FAIL"):
            failed.append(k)
        if v["result"] == "NOT_MEASURED" and (k == "shadows" or a["bands"][k]["result"] == "PASS"):
            missing.append(k)
    return dict(failed=failed, missing=missing, passed=not (failed or missing))


def run(out):
    if screen.digest(sc.b0.CLI) != json.loads(REG.read_bytes())["cli"]:
        raise ValueError("Unregistered CLI")
    row = next(r for n,r,_ in selection() if n == CLIP)
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    def read(p):
        return cv2.cvtColor(cv2.imread(p, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB)
    sources = [read(p) for p in row["sdr_frames"]]
    truth = [hdr_io.decode_hdr_u16(read(p), storage) for p in row["hdr_frames"]]
    prepare(out, row, truth, sources)
    hashes = json.loads((out/"sources.json").read_bytes())
    def render(task):
        _, a, c = task
        screen.render(out, task)
        if screen.digest(out/"pilot"/(a+".mkv")) != hashes[a]:
            raise ValueError("Source changed")
        print("Rendered", a, c, flush=True)
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(render, [("pilot", a, c) for a in ARMS for c in (DEFAULT, "agx")]))
    data = {}
    for arm in ARMS:
        data[arm] = {c: score(out, arm, c, truth, sources) for c in (DEFAULT, "agx")}
        print("Measured", arm, flush=True)
    drop = data["clean"][DEFAULT]["signed"]-data["replay"][DEFAULT]["signed"]
    level = data["stored"][DEFAULT]["signed"]
    agx = {a: compare(data[a][DEFAULT], data[a]["agx"]) for a in ARMS[:3]}
    result = dict(sources=hashes, rows=data, compression_drop=drop,
                  compression_majority=level < 0 and drop > -.5*level,
                  transfer=compare(data["clean"][DEFAULT], data["clean709"][DEFAULT]),
                  agx=agx, agx_passed=all(x["passed"] for x in agx.values()))
    screen.dump(out/"results.json", result)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out", type=Path)
    cv2.setNumThreads(1)
    run(parser.parse_args().out.resolve())
