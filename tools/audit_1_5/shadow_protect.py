"""RC1 black protection development screen, with unmodified B0 input clips."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import tempfile

import cv2
import numpy as np

from shadow_stages import classify, decoded, dev, W2020
from shadow_luma import assess


def render(cli, base, work, rows, jobs):
    if hashlib.sha256(cli.read_bytes()).hexdigest() != "639f3de47cc64ce54408c20df3103337fb5f185b506a24218e2d926ca43762a5":
        raise ValueError("RC1 CLI changed")
    grade = work/"protected.json"
    grade.write_text(json.dumps(dict(json.loads(dev.b0.GRADE.read_text()), protect_black=True)))

    def one(row):
        prefix = dev.b0.clip_name(row)+".24"
        src = base/(prefix+".sdr.mkv")
        movie = work/(prefix+".protected.master.mkv")
        dev.b0.run([str(cli), "video", "-", str(src), "--output", str(movie), "--format", "ffv1rgb16",
                    "--grade", str(grade), "--input-transfer", "rec709", "--input-primaries", "rec709"])
        report = json.loads(Path(str(movie)+".json").read_text())
        if not report.get("protect_black") or report["clean_skies"] == "off" or report["static_hold"] != "on":
            raise ValueError("Unexpected grade")
        print(prefix, report["clean_skies"], flush=True)

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        list(pool.map(one, rows))


def selection(base):
    rows = dev.all_clips(base/"phase_a_manifest.jsonl")
    groups = json.loads((base/"g02_phase_a_clips.json").read_text())
    names = groups["fail"]+groups["control"]
    if len(names) != 7 or sorted(map(dev.b0.clip_name, rows)) != sorted(names):
        raise ValueError("Phase A mismatch")
    return rows


def counts(peak, source, before, after):
    black = peak == 0
    faint = (peak > 0) & (peak <= 8*257)
    original = (source > 0) & (source <= 8)
    lost = before & ~after
    return dict(black=int(black.sum()), lifted_before=int((black & before).sum()),
                lifted_after=int((black & after).sum()), faint=int(faint.sum()),
                new_faint_zero=int((faint & lost).sum()), png_faint=int(original.sum()),
                new_png_zero=int((original & lost).sum()),
                png_lost_at_decoded_black=int((original & lost & black).sum()))


def inspect(row, args, work, out):
    name = dev.b0.clip_name(row)
    prefix = name+".24"
    base = args.base
    manifest = base.parent/"corpora/rudra_g02_dev48_1_5/manifest.jsonl"
    old = json.loads((args.root/"pq-acceptance-g02"/(prefix+".shipped.json")).read_text())
    score = dev.score_one(work, manifest, row, 24, "protected")
    result = assess(old, score)
    (out/(name+".json")).write_text(json.dumps(score, allow_nan=False))
    peak = decoded(base/(prefix+".sdr.mkv"), (48,720,1280,3)).max(-1)
    before = dev.decode_codes(base/(prefix+".shipped.master.mkv"), 1280, 720).max(-1) > 0
    raw = dev.decode_codes(work/(prefix+".protected.master.mkv"), 1280, 720)
    source = np.stack([cv2.imread(p).max(-1) for p in row["sdr_frames"]])
    result["detail"] = counts(peak, source, before, raw.max(-1) > 0)
    for key in ("lifted_after", "new_faint_zero"):
        if result["detail"][key]:
            result["failures"].append(key)
    selected = args.root/"g02-stages"/(name+".csv")
    if selected.exists():
        points = np.genfromtxt(selected, names=True, delimiter=",")
        t, r, c = [points[k].astype(int) for k in ("frame", "row", "column")]
        lut = dev.b0.pq_to_nits(np.arange(65536)/65535.).astype(np.float32)
        values = np.full((len(t), 2), np.nan)
        for i, frame in enumerate(raw):
            area = cv2.resize(lut[frame] @ W2020, (960,540), interpolation=cv2.INTER_AREA)
            for j in (0,1):
                mask = t == i+1-j
                values[mask,j] = area[r[mask], c[mask]]
        if not np.isfinite(values).all():
            raise ValueError("Missing pair")
        result["selected"] = classify(values, points["reference_step"])[1]
        np.savetxt(out/(name+".csv"), np.column_stack((t, r, c, points["reference_step"], values)),
                   delimiter=",", header="frame,row,column,reference_step,protected_old,protected_new",
                   comments="", fmt="%.15g")
    print(name, result["candidate"], result["counts"], result["failures"], flush=True)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--base", type=Path, default=Path("G:/datasets/g02_dev48_1_5"))
    parser.add_argument("--cli", type=Path, default=Path("build/rc1_app_audit/cli/Release/rudra-native.exe"))
    parser.add_argument("--existing", type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    rows = selection(args.base)
    out = args.root/"g02-protect"
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(max_workers=args.jobs) as pool:
        work = args.existing or Path(tmp)
        if not args.existing:
            render(args.cli.resolve(), args.base, work, rows, args.jobs)
        results = list(pool.map(lambda row: inspect(row, args, work, out), rows))
    if sum(sum(r.get("selected", {}).get(k, 0) for k in ("opposite", "quiet", "zeros", "follows"))
           for r in results) != 497:
        raise ValueError("Fixed pair mismatch")
    means = {k:float(np.mean([r["changes"][k] for r in results])) for k in ("pu_-3ev", "pu_+3ev")}
    rejected = any(r["failures"] for r in results) or min(means.values()) < -.10
    (out/"summary.json").write_text(json.dumps(dict(rows=results, means=means, rejected=rejected),
                                               indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
