"""Offline G02 rejection pilot. Uses the original source masks for scoring only."""
import argparse
import json
from pathlib import Path

import cv2
import numpy as np

from tools.t3.shadow_input import MANIFEST, FOLDER, decoded, selection, hdr_io
from tools.t3.truth_partition import QaMeter, Encoding, load_config, stats, sc

CLIP = "tif_white_studio_06_4k_0-8_1"
LUT = sc.b0.pq_to_nits(np.arange(65536)/65535.)


class ShadowHistory:
    def __init__(self):
        self.history = []

    def apply(self, rgb, code, cut=False):
        if cut or (self.history and self.history[-1][0].shape != code.shape):
            self.history.clear()
        y = rgb @ sc.W2020
        log = np.log2(np.maximum(y, 1e-12))
        peak = code.max(-1)/65535.
        keep = (peak > .02) & (peak < 64/255) & (y > 0)
        total = log.copy()
        count = np.ones(y.shape, np.uint8)
        for old_code, old_log, valid in reversed(self.history):
            keep &= valid & np.all(code == old_code, axis=-1) & (np.abs(log-old_log) <= .5)
            total[keep] += old_log[keep]
            count[keep] += 1
        self.history = self.history[-1:] + [(code.copy(), log, y > 0)]
        out = rgb.copy()
        select = count > 1
        out[select] *= np.exp2(total[select]/count[select]-log[select])[:, None]
        return out


def requantize(before, after):
    result = before.copy()
    changed = np.any(before != after, axis=-1)
    values = after[changed]
    idx = np.clip(np.searchsorted(LUT, values), 1, 65535)
    result[changed] = np.where(values-LUT[idx-1] < LUT[idx]-values, LUT[idx-1], LUT[idx])
    return result


def local_report(levels, motion, releases, delayed):
    counts = [sum(map(len, x["shipped"])) for x in (levels, motion)]
    result = dict(level_samples=counts[0], motion_pairs=counts[1], releases=releases, delayed=delayed)
    for k in levels:
        result[k] = dict(level=float(np.mean(np.concatenate(levels[k]))) if counts[0] else None,
                         motion=float(np.quantile(np.concatenate(motion[k]), .95)) if counts[1] else None)
    a, b = result["shipped"], result["candidate"]
    result["complete"] = min(*counts, releases) >= 1000
    result["failures"] = [k for k, limit in (("level", .01), ("motion", .02))
                          if a[k] is not None and b[k] > a[k]+limit]
    if delayed:
        result["failures"].append("release")
    result["passed"] = result["complete"] and not result["failures"]
    return result


def run(path, local=False, name=CLIP):
    import master
    _, clip, old = next(x for x in selection() if x[0] == name)
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    meta = json.loads((FOLDER/(name+".shipped.part.mkv.json")).read_bytes())
    light = master.decode_master(FOLDER/(name+".shipped.mkv"), 1280, 720)
    actual = decoded(FOLDER/(name+".sdr.mkv"), light.shape)
    cfg = load_config(None)
    meters = {k: QaMeter(Encoding("rec2020", 1., "display"), cfg, None, None) for k in ("shipped", "candidate")}
    history = ShadowHistory()
    previous = {}
    residual = {k: [] for k in meters}
    levels = {k: [] for k in meters}
    changed = 0
    local_levels = {k: [] for k in meters}
    local_motion = {k: [] for k in meters}
    releases = delayed = 0
    for i, (sp, tp, rgb, code) in enumerate(zip(clip["sdr_frames"], clip["hdr_frames"], light, actual, strict=True)):
        src, raw = (cv2.cvtColor(cv2.imread(p, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB) for p in (sp, tp))
        truth = hdr_io.decode_hdr_u16(raw, storage) @ sc.W709 * storage.diffuse_white_nits
        truth_log = np.log2(np.maximum(truth, .005))
        cut = i in meta["scene_cuts"]
        filtered = requantize(rgb, history.apply(rgb, code, cut))
        touched = np.any(filtered != rgb, axis=-1)
        changed += int(touched.sum())
        if local and i and not cut:
            release = last_touched & np.any(code != last_code, axis=-1)
            releases += int(release.sum())
            delayed += int((release & touched).sum())
            moving = (touched | last_touched) & (np.abs(truth_log-last_log) > .10)
        top = src.max(-1)
        shadow = (top >= 1) & (top < 64)
        for k, value in (("shipped", rgb), ("candidate", filtered)):
            meters[k].add(value.astype(np.float32), source_codes=src, frame_number=i)
            error = np.log2(np.maximum(value @ sc.W2020, .005))-truth_log
            levels[k].append(np.abs(error[shadow]))
            if local:
                local_levels[k].append(np.abs(error[touched]))
                if i and not cut:
                    local_motion[k].append(np.abs(error[moving]-previous[k][moving]))
            if i and not cut:
                changing = shadow & last_shadow & (np.abs(truth_log-last_log) > .10)
                residual[k].append(np.abs(error[changing]-previous[k][changing]))
            previous[k] = error
        last_log, last_shadow = truth_log, shadow
        last_touched, last_code = touched, code
    report = {}
    for k, meter in meters.items():
        if name != CLIP:
            report[k] = dict(bands={b: stats(h, cfg) for b, h in meter.bands.items()}, cuts=meter.cuts)
            continue
        changes = np.concatenate(residual[k])
        if changes.size < 1000:
            raise ValueError("Insufficient changing shadow support")
        report[k] = dict(bands={b: stats(h, cfg) for b, h in meter.bands.items()}, cuts=meter.cuts,
                         changing_pairs=len(changes), residual=float(np.quantile(changes, .95)),
                         level_mae=float(np.mean(np.concatenate(levels[k]))))
    a, b = report["shipped"], report["candidate"]
    for band, val in a["bands"].items():
        if val["result"] != old["verdict"][band] or (None if val["p95"] is None else round(val["p95"], 6)) != old["p95"][band]:
            raise ValueError("Legacy mismatch "+band)
    if name != CLIP:
        if not local:
            raise ValueError("Require local evaluation")
        return dict(clip=name, **report, local=local_report(local_levels, local_motion, releases, delayed))
    checks = dict(shadows=b["bands"]["shadows"]["result"] == "PASS",
                  equal_support=b["bands"]["shadows"]["pairs"] == a["bands"]["shadows"]["pairs"],
                  no_new_failures=all(v["result"] != "FAIL" or a["bands"][band]["result"] == "FAIL"
                                      for band, v in b["bands"].items()),
                  cuts=b["cuts"] == a["cuts"], residual=b["residual"] <= a["residual"]+.02,
                  level=b["level_mae"] <= a["level_mae"]+.01)
    result = dict(clip=CLIP, changed_pixels=changed, **report, checks=checks, passed=all(checks.values()))
    if local:
        if result != json.loads((sc.REPO/"reports/h0/g02_shadow_fir.json").read_bytes()):
            raise ValueError("Pilot changed")
        result = local_report(local_levels, local_motion, releases, delayed)
    with path.open("x") as out:
        json.dump(result, out, indent=2, allow_nan=False)
    print(result)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    parser.add_argument("--local", action="store_true")
    args = parser.parse_args()
    run(args.output, args.local)
