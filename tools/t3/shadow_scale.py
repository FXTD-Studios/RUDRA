"""White Studio log-light accounting. Intermediate SDR stages are proxies."""
import argparse
import json
from pathlib import Path

import cv2
import numpy as np

from tools.t3.shadow_fir import CLIP, sc
from tools.t3.shadow_input import MANIFEST, FOLDER, decoded, selection, hdr_io
import master
from pipeline import sdr_paths


def srgb(x):
    return np.where(x <= .04045, x/12.92, ((x+.055)/1.055)**2.4)


def shifts(clean, src):
    center = clean[1:-1, 1:-1].astype(np.int16)
    return [float(np.abs(center-other).mean()) for other in
            (src[1:-1, 1:-1], src[:-2, 1:-1], src[2:, 1:-1], src[1:-1, :-2], src[1:-1, 2:])]


def run():
    _, row, _ = next(r for r in selection() if r[0] == CLIP)
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    light = master.decode_master(FOLDER/(CLIP+".shipped.mkv"), 1280, 720)
    actual = decoded(FOLDER/(CLIP+".sdr.mkv"), light.shape)
    logs, offsets = [], []
    for sp, tp, rgb, code in zip(row["sdr_frames"], row["hdr_frames"], light, actual, strict=True):
        md = json.loads((MANIFEST.parent/"meta"/(Path(sp).stem+".json")).read_bytes())
        recipe = md["sdr_render"]
        if (recipe["oetf"], recipe["path"], md["pose"]["ev"]) != ("srgb", "agx", 0):
            raise ValueError("Unexpected recipe")
        src, raw = (cv2.cvtColor(cv2.imread(p, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB) for p in (sp, tp))
        truth = hdr_io.decode_hdr_u16(raw, storage)
        clean = sdr_paths.render_codes(truth, recipe)
        rounded = np.rint(clean*255).astype(np.uint8)
        offsets.append(shifts(rounded, src))
        top = src.max(-1)
        m = (top >= 1) & (top < 64)
        dec = code[m]/65535.
        stages = [truth[m], srgb(clean[m].astype(float)), srgb(rounded[m]/255.),
                  srgb(src[m]/255.), srgb(dec), dec**2.4]
        values = [x @ sc.W709 * 203 for x in stages] + [rgb[m] @ sc.W2020]
        logs.append(np.log2(np.maximum(values, .005)))
    y = np.concatenate(logs, axis=1)
    diff = np.diff(y, axis=0)
    total = y[-1]-y[0]
    shift = np.mean(offsets, axis=0)
    if (len(logs) != 9 or len(total) != 1064585 or abs(abs(total).mean()-4.000334695) > .00001
            or abs(diff.mean(axis=1).sum()-total.mean()) > 1e-6 or shift[0] >= min(shift[1:])):
        raise ValueError("Inconsistent pilot or alignment "+str(shift))
    names = ("recipe", "rounding", "stored_png", "video_decode", "transfer_proxy", "master_vs_proxy")
    return dict(samples=len(total), offsets=shift.tolist(), signed=float(total.mean()), mae=float(abs(total).mean()),
                stages={k: dict(signed=float(x.mean()), absolute=float(abs(x).mean())) for k,x in zip(names,diff)},
                majority=bool(total.mean() < 0 and diff[4].mean() < .5*total.mean()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    result = run()
    with args.out.open("x") as f:
        json.dump(result, f, allow_nan=False, indent=2)
    print(result)
