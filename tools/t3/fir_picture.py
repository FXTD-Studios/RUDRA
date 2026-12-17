"""G02 offline picture and trail screen. See configs/experiments/g02_fir_picture_1_5.json."""
import argparse
import hashlib
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import cv2
import numpy as np

from tools.t3.shadow_fir import CLIP, ShadowHistory, requantize, sc
from tools.t3.shadow_input import MANIFEST, FOLDER, decoded, selection, inputs, hdr_io
from tools.t3.truth_partition import QaMeter, Encoding, load_config, stats
import master
import step9_baselines as b9
import step10_baselines as s10


def sample():
    rows = {sc.sd.name_of(r): r for r in inputs(MANIFEST)}
    old = {}
    for line in (FOLDER/"smoothing_check.jsonl").read_bytes().splitlines():
        if b"tears" in line.lower():
            continue
        r = json.loads(line)
        if r["kind"] == "real" and r["variant"] == "shipped":
            old[r["clip"]] = r
    blocked = {r["scene_id"] for _, r, _ in selection()}
    chosen = [CLIP]
    for look in sorted({v["look"] for v in old.values()}):
        name = next(n for n in sorted(rows) if rows[n]["scene_id"] not in blocked and old[n]["look"] == look)
        blocked.add(rows[name]["scene_id"])
        chosen.append(name)
    if len(chosen) != 9 or set(rows) != set(old):
        raise ValueError("Development sample mismatch")
    return [(n, rows[n], old[n]) for n in chosen]


def supported():
    blocked = {r["scene_id"] for _, r, _ in selection()+sample()}
    rows = {sc.sd.name_of(r): r for r in inputs(MANIFEST) if r["scene_id"] not in blocked}
    out = []
    for line in (FOLDER/"smoothing_check.jsonl").read_bytes().splitlines():
        if b"tears" in line.lower():
            continue
        r = json.loads(line)
        if (r["clip"] in rows and r["kind"] == "real" and r["variant"] == "shipped"
                and r["verdict"]["shadows"] != "NOT_MEASURED" and r["pu_+3ev"] is not None):
            out.append((r["clip"], rows[r["clip"]], r))
    if len(out) != 11 or len({x[0] for x in out}) != 11:
        raise ValueError("Unexpected support")
    return sorted(out)


def diagnostics(values):
    truth, pred, fit = np.concatenate(values, axis=1)
    def log(x):
        return np.log2(np.maximum(x, .005))
    err = log(pred) - log(truth)
    def mean(x):
        return float(x.mean()) if x.size else None
    return dict(n=len(err), median=float(np.median(err)) if err.size else None,
                mae=mean(abs(err)), fitted_mae=mean(abs(log(pred*fit)-log(truth))[np.isfinite(fit)]),
                truth_floor=mean(truth <= .005), output_floor=mean(pred <= .005),
                below=mean(truth < 2.03), low_mae=mean(abs(err[truth < 2.03])),
                high_mae=mean(abs(err[truth >= 2.03])))


def evaluate(a, b, delayed):
    failures = []
    complete = a["fits"] == b["fits"] == 9
    for k, sign, limit in (("pu_-3ev", -1, .1), ("pu_+3ev", -1, .1), ("trail_p95", 1, .02)):
        if a[k] is None or b[k] is None:
            complete = False
        elif sign*(b[k]-a[k]) > limit:
            failures.append(k)
    for k, x in a["bands"].items():
        y = b["bands"][k]
        if x["pairs"] != y["pairs"] or (y["result"] == "FAIL" and (k == "shadows" or x["result"] != "FAIL")):
            failures.append(k)
    if b["bands"]["shadows"]["result"] == "NOT_MEASURED":
        complete = False
    if a["cuts"] != b["cuts"] or delayed:
        failures.append("cut or release")
    return dict(failures=failures, verdict="FAIL" if failures else "PASS" if complete else "INCOMPLETE")


def measure(job, replay=None):
    name, row, old = job
    clipped = [Path(p).stem for p in row["sdr_frames"]
               if json.loads((MANIFEST.parent/"meta"/(Path(p).stem+".json")).read_bytes())["clipped_fraction"]]
    if replay is not None:
        audit = json.loads((sc.REPO/"reports/h0/g02_reference_replay.json").read_bytes())
        if name != audit["clip"] or not audit["passed"] or len(audit["frames"]) != 9:
            raise ValueError("Unexpected replay")
    elif clipped:
        return dict(clip=name, look=old["look"], verdict="FAIL", failures=["reference clipped"],
                    clipped_frames=clipped)
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    white = storage.diffuse_white_nits
    meta = json.loads((FOLDER/(name+".shipped.part.mkv.json")).read_bytes())
    light = master.decode_master(FOLDER/(name+".shipped.mkv"), 1280, 720)
    if (white, storage.floor_nits, len(light)) != (203., .005, 9):
        raise ValueError(name)
    codes = decoded(FOLDER/(name+".sdr.mkv"), light.shape)
    cfg = load_config(None)
    meters = [QaMeter(Encoding("rec2020", 1., "display"), cfg, None, None) for _ in range(2)]
    history = ShadowHistory()
    outputs, scores = [[], []], [[], []]
    truths, sources, dark, gains, peaks = [], [], [], [], []
    delayed = touched = 0
    for i, (sp, tp, rgb, code) in enumerate(zip(row["sdr_frames"], row["hdr_frames"], light, codes, strict=True)):
        md = json.loads((MANIFEST.parent/"meta"/(Path(sp).stem+".json")).read_bytes())
        src, raw = (cv2.cvtColor(cv2.imread(p, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB) for p in (sp, tp))
        truth = hdr_io.decode_hdr_u16(raw, storage).astype(np.float64)
        if replay is not None:
            info = audit["frames"][i]
            path = replay/(Path(tp).stem+".npy")
            if info["file"] != path.name or hashlib.sha256(path.read_bytes()).hexdigest() != info["sha256"]:
                raise ValueError("Changed reference")
            linear = np.load(path, allow_pickle=False)
            if not np.array_equal(hdr_io.encode_hdr_u16(linear, storage)[0], raw):
                raise ValueError("Reference does not reproduce stored codes")
            truth = linear.astype(np.float64)
        if (Path(sp).stem != Path(tp).stem or md["stem"] != Path(sp).stem or md["frame"] != i
                or 1000*md["clip"]+md["frame"] != row["frame_numbers"][i]
                or truth.shape != src.shape or src.shape != rgb.shape or (md["clipped_fraction"] and replay is None)):
            raise ValueError("Pair mismatch "+sp)
        peaks.append(abs(float(truth.max())*white/md["peak_nits"]-1))
        if peaks[-1] > .001:
            raise ValueError("Peak mismatch "+sp)
        cut = i in meta["scene_cuts"]
        new = requantize(rgb, history.apply(rgb, code, cut))
        changed = np.any(new != rgb, axis=-1)
        touched += int(changed.sum())
        if i and not cut:
            delayed += int((changed & previous & np.any(code != codes[i-1], axis=-1)).sum())
        previous = changed
        truths.append(truth)
        sources.append(src)
        m = src.max(-1)/255.
        ty = (truth @ s10.M709_2020.T.astype(np.float64)) @ b9.W2020
        for j, frame in enumerate((rgb, new)):
            meters[j].add(frame.astype(np.float32), source_codes=src, frame_number=i)
            pred = frame/white
            outputs[j].append(pred)
            py = pred @ b9.W2020
            k = s10.fit(py, ty, m)
            if k is not None:
                scores[j].append(b9.score(py*k, ty, m))
            if j == 0:
                gains.append(k)
                mask = (m > 0) & (m < 64/255)
                y = truth[mask] @ sc.W709 * white
                dark.append(np.array([y, rgb[mask] @ sc.W2020, np.full_like(y, k if k else np.nan)]))
    arms = []
    for meter, frames, results in zip(meters, outputs, scores):
        arm = dict(fits=len(results), trail_p95=sc.trail_p95(frames, truths, sources),
                   bands={b: stats(h, cfg) for b, h in meter.bands.items()}, cuts=meter.cuts)
        for ev in ("pu_-3ev", "pu_+3ev"):
            arm[ev] = float(np.mean([r[ev] for r in results])) if results else None
        arms.append(arm)
    a, b = arms
    for key in ("pu_-3ev", "pu_+3ev", "trail_p95"):
        if replay is None and a[key] != old[key] and (None in (a[key], old[key]) or abs(a[key]-old[key]) > 1e-5):
            raise ValueError("Baseline mismatch "+name+" "+key)
    for band, v in a["bands"].items():
        q = v["p95"]
        if (None if q is None else round(q, 6)) != old["p95"][band] or v["result"] != old["verdict"][band]:
            raise ValueError("Band mismatch "+name)
    result = dict(clip=name, look=old["look"], peak_relative_max=max(peaks), gains=gains,
                  shadows=diagnostics(dark), changed=touched, delayed=delayed, shipped=a, candidate=b,
                  **evaluate(a, b, delayed))
    if replay is not None:
        result["float_minus_historical"] = {k: a[k]-old[k] for k in ("pu_-3ev", "pu_+3ev", "trail_p95")}
        if touched < 1000 and result["verdict"] == "PASS":
            result["verdict"] = "INCOMPLETE"
    print(name, result["verdict"], result["failures"], flush=True)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--supported", action="store_true")
    group.add_argument("--replay", type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    if args.replay:
        job = next(x for x in supported() if x[0] == "tif_modern_buildings_night_4k_1000-1008_1")
        with args.output.open("x") as out:
            json.dump(measure(job, args.replay), out, indent=2, allow_nan=False)
        raise SystemExit(0)
    with args.output.open("x") as out, ThreadPoolExecutor(max_workers=2) as pool:
        for result in pool.map(measure, supported() if args.supported else sample()):
            if args.supported and result["verdict"] == "PASS" and result["changed"] < 1000:
                result["verdict"] = "INCOMPLETE"
            print(json.dumps(result, allow_nan=False), file=out, flush=True)
