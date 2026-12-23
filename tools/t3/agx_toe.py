"""Registered offline AgX toe test, no product integration."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil

import cv2
import numpy as np

from tools.t3.shadow_factor import (CLIP, sc, MANIFEST, FOLDER, DEFAULT, REG, screen,
                                    metrics, compare, hdr_io, selection)
from tools.t3.shadow_input import decoded
from tools.t3.shadow_fir import requantize
from tools.t3.fir_picture import supported


def smooth(t):
    t = np.clip(t, 0, 1)
    return t*t*(3-2*t)


def mix(base, other, peak):
    y, target = base @ sc.W2020, other @ sc.W2020
    good = (y > 0) & (target > 0) & (peak > 0) & (peak < 128)
    weight = smooth(peak[good]/5)*smooth((128-peak[good])/64)
    gain = np.clip(np.log2(target[good]/y[good]), -4, 4)
    result = base.copy()
    result[good] *= np.exp2(weight*gain)[:, None]
    return result


def drops(peak, luminance):
    bins = np.rint(peak).astype(int)
    use = (bins >= 1) & (bins <= 128)
    indices = np.argsort(bins[use])
    values = luminance[use][indices]
    bounds = np.cumsum(np.bincount(bins[use], minlength=129))
    medians = {k: float(np.median(values[a:b])) for k,(a,b) in
               enumerate(zip(bounds, bounds[1:]), 1) if b-a >= 100}
    return [k for k in medians if k-1 in medians and medians[k] < medians[k-1]*2**(-.10)]


def test_clip(out, job):
    name, row, old = job
    folder = out/name
    folder.mkdir()
    src = folder/"stored.mkv"
    shutil.copyfile(FOLDER/(name+".sdr.mkv"), src)
    digest = screen.digest(src)
    codes = decoded(src, (9, 720, 1280, 3))
    peak = codes.max(-1)/257.
    del codes
    images, cuts = [], []
    for curve in (DEFAULT, "agx"):
        screen.render(out, (name, "stored", curve))
        movie = folder/f"stored_{curve}.mkv"
        meta = json.loads(movie.with_suffix(".part.mkv.json").read_bytes())
        if (meta["source_curve"] != curve or meta["temporal_smoothing"] != .25
                or screen.digest(src) != digest or meta["mastering_peak_nits"] != 1000):
            raise ValueError("Render drift")
        cuts.append(meta["scene_cuts"])
        images.append(screen.decode(movie, (9, 720, 1280, 3)))
    base, other = images
    if not np.array_equal(base, screen.decode(FOLDER/(name+".shipped.mkv"), base.shape)):
        raise ValueError("Shipped pixels changed")
    new = np.stack([requantize(x, mix(x,y,p)) for x,y,p in zip(base,other,peak,strict=True)])
    if np.any(np.any(new != base, axis=-1) & ((peak >= 128) | (peak == 0))):
        raise ValueError("Changed protected pixels")
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    def read(p):
        return cv2.cvtColor(cv2.imread(p, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB)
    sources = [read(p) for p in row["sdr_frames"]]
    refs = [hdr_io.decode_hdr_u16(read(p), storage) for p in row["hdr_frames"]]
    arms = []
    for rgb, c in zip((base, new), cuts, strict=True):
        arm = metrics(rgb, refs, sources, c, hashlib.sha256(rgb).hexdigest())
        arm["drops"] = drops(peak, rgb @ sc.W2020)
        arms.append(arm)
    a,b = arms
    for k in ("pu_-3ev", "pu_+3ev", "trail"):
        if abs(a[k]-old["trail_p95" if k == "trail" else k]) > 1e-5:
            raise ValueError("Score mismatch "+k)
    checks = compare(a,b)
    if set(b["drops"])-set(a["drops"]):
        checks["failed"].append("reversals")
    if any(x["pairs"] != b["bands"][k]["pairs"] for k,x in a["bands"].items()):
        checks["failed"].append("coverage")
    checks["passed"] = not (checks["failed"] or checks["missing"])
    print(name, checks, flush=True)
    return dict(clip=name, source=digest, shipped=a, candidate=b, **checks)


def run(out):
    if screen.digest(sc.b0.CLI) != json.loads(REG.read_bytes())["cli"]:
        raise ValueError("Unregistered CLI")
    jobs = [next(r for r in selection() if r[0] == CLIP),
            next(r for r in supported() if r[0] == "tif_rostock_arches_4k_0-8_1")]
    out.mkdir()
    for curve in (DEFAULT, "agx"):
        screen.dump(out/(curve+".json"), dict(analytic=True, source_curve=curve))
    with (out/"results.jsonl").open("x") as log:
        for job in jobs:
            print(json.dumps(test_clip(out, job), allow_nan=False), file=log, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out", type=Path)
    cv2.setNumThreads(1)
    run(parser.parse_args().out.resolve())
