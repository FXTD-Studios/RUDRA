"""Registered G02 phase B. Stop on a failed batch and retain all completed evidence."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import subprocess
import cv2
import numpy as np
from shadow_luma import dev

BASE = Path("G:/datasets/g02_dev48_1_5")
MANIFEST = Path("G:/datasets/corpora/rudra_g02_dev48_1_5/manifest.jsonl")


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def source(row, fps, out):
    # Retiming the same 48 pictures avoids ffconcat's 25 Hz timestamp rounding.
    name = dev.b0.clip_name(row)
    src = out/f"{name}.{fps}.sdr.mkv"
    if not src.exists():
        part = src.with_suffix(".part.mkv")
        subprocess.run(["ffmpeg","-v","error","-xerror","-f","image2pipe","-framerate",str(fps),
                        "-c:v","png","-i","-","-vf","scale=out_color_matrix=bt709:out_range=tv",
                        "-fps_mode","passthrough","-c:v","ffv1","-pix_fmt","yuv420p","-color_primaries","bt709",
                        "-color_trc","bt709","-colorspace","bt709","-color_range","tv",part],
                       input=b"".join(Path(f).read_bytes() for f in row["sdr_frames"]),check=True)
        part.rename(src)
    def read(path):
        return subprocess.check_output(["ffmpeg","-v","error","-xerror","-i",path,"-fps_mode","passthrough",
                                        "-pix_fmt","yuv420p","-f","rawvideo","-"])
    raw = read(src)
    if len(raw) != 48*1280*720*3//2 or raw != read(BASE/f"{name}.24.sdr.mkv"):
        raise ValueError("Source frame mismatch: "+name)
    return hashlib.sha256(raw).hexdigest()


def evaluate(scores):
    before, after = scores
    failures = []
    band = after["verdict"]["shadows"]
    if band == "FAIL" or (band == "NOT_MEASURED" and before["verdict"]["shadows"] != band):
        failures.append("shadows")
    for key, value in before["verdict"].items():
        if value == "PASS" and after["verdict"][key] == "FAIL":
            failures.append("regression_"+key)
    if before["cuts"] != after["cuts"] or before["qa_cuts"] != after["qa_cuts"]:
        failures.append("cuts")
    if abs(after["pairs"]-before["pairs"]) > .01*before["pairs"]:
        failures.append("support")
    for key, limit, support in [("shadow_level_mae",.01,"shadow_level_n"),("shadow_motion_p95",.02,"shadow_motion_n"),
                                ("pu_-3ev",-.5,None),("pu_+3ev",-.5,None)]:
        if support and before[support] < 1000:
            continue
        if any(r[key] is None or not np.isfinite(r[key]) for r in scores):
            failures.append("missing_"+key)
            continue
        delta = after[key]-before[key]
        if delta > limit if limit > 0 else delta < limit:
            failures.append(key)
    return failures


def run_one(item, cli, out, sha):
    row, fps = item
    name = dev.b0.clip_name(row)
    target = out/f"{name}.{fps}.result.json"
    if target.exists():
        result = json.loads(target.read_text())
        if result["cli"] != sha:
            raise ValueError("Stale CLI result")
        return result
    src = source(row, fps, out)
    scores = []
    for variant in ("shipped","patch"):
        dev.render_one(cli,row,out,fps,variant)
        report = json.loads((out/f"{name}.{fps}.{variant}.part.mkv.json").read_text())
        if (len(report["frames"]) != 48 or str(report["timing"]["fps"]) != str(fps)
                or report.get("shadow_filter") != ("patch" if variant == "patch" else None)):
            raise ValueError("Unexpected CLI render: "+name)
        score = dev.score_one(out,MANIFEST,row,fps,variant)
        temporal = score.pop("qa")["measured"]["temporal"]
        score.update(cuts=report["scene_cuts"],qa_cuts=temporal["cuts"],
                     pairs=temporal["still_pixel_flicker"]["shadows"]["pixels"])
        scores.append(score)
    if digest(cli) != sha:
        raise ValueError("CLI changed")
    result = dict(clip=name,fps=fps,cli=sha,source=src,scores=scores,failures=evaluate(scores))
    target.write_text(json.dumps(result,indent=2))
    print(name,fps,scores[1]["p95"]["shadows"],result["failures"],flush=True)
    return result


def diagnostic_identity(result, out):
    """Only bilateral missing PU scores can continue. Never clear a failed row."""
    failed = result["failures"]
    keys = ("pu_-3ev", "pu_+3ev")
    if not failed or set(failed) != {"missing_"+k for k in keys}:
        return False
    if any(score[k] is not None for score in result["scores"] for k in keys):
        return False
    name = f"{result['clip']}.{result['fps']}"
    hashes = {}
    for variant in ("shipped", "patch"):
        raw = dev.decode_codes(out/f"{name}.{variant}.master.mkv",1280,720)
        if raw.shape != (48,720,1280,3) or raw.dtype != np.uint16:
            raise ValueError("Invalid diagnostic master")
        hashes[variant] = hashlib.sha256(memoryview(raw).cast("B")).hexdigest()
        del raw
    (out/f"{name}.identity.json").write_text(json.dumps(hashes,indent=2))
    return hashes["shipped"] == hashes["patch"]


def main(cli,out,diagnostic=False):
    sha = digest(cli)
    if json.loads((Path("reports/rc1_app_audit/g02-export/panel/export-parity.json")).read_text())["cli_sha256"] != sha:
        raise ValueError("Phase A binary required")
    out.mkdir(parents=True,exist_ok=True)
    marker = out/"cli.sha256"
    if marker.exists() and marker.read_text() != sha:
        raise ValueError("Use a new output directory")
    marker.write_text(sha)
    dev.VARIANTS["patch"] = ["--shadow-filter","patch"]
    cv2.setNumThreads(1)
    rows = dev.all_clips(MANIFEST)
    names = json.loads((BASE/"g02_phase_a_clips.json").read_text())["fail"]
    order = {name:i for i,name in enumerate(names)}
    rows.sort(key=lambda r:order.get(dev.b0.clip_name(r),3))
    if len(set(map(dev.b0.clip_name,rows))) != 96 or len(rows) != 96:
        raise ValueError("Unexpected panel")
    jobs = [(r,fps) for r in rows for fps in (60,30,24)]
    completed = []
    with ThreadPoolExecutor(max_workers=3) as pool:
        for i in range(0,len(jobs),3):
            batch = list(pool.map(lambda j:run_one(j,cli,out,sha),jobs[i:i+3]))
            completed.extend(batch)
            if any(r["failures"] and not (diagnostic and diagnostic_identity(r,out)) for r in batch):
                raise SystemExit("Phase B failed. Remaining clips untested.")
    measured = {r["clip"] for r in completed if r["scores"][1]["verdict"]["shadows"]=="PASS"}
    if diagnostic:
        summary = dict(passed=False, diagnostic=True, completed=len(completed), measured_clips=len(measured),
                       missing=[r["scores"][1]["render"] for r in completed if r["failures"]],
                       not_measured=sum(r["scores"][1]["verdict"]["shadows"]=="NOT_MEASURED" for r in completed))
        (out/"diagnostic.json").write_text(json.dumps(summary,indent=2))
        raise SystemExit("Diagnostics complete. Missing scores still block qualification.")
    means = {key:float(np.mean([r["scores"][1][key]-r["scores"][0][key] for r in completed]))
             for key in ("pu_-3ev","pu_+3ev")}
    summary = dict(measured_clips=len(measured),mean_changes=means,
                   not_measured=sum(r["scores"][1]["verdict"]["shadows"]=="NOT_MEASURED" for r in completed),
                   passed=len(measured)>=20 and min(means.values())>=-.10)
    (out/"summary.json").write_text(json.dumps(summary,indent=2))
    if not summary["passed"]:
        raise SystemExit("Phase B failed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli",type=Path)
    parser.add_argument("out",type=Path)
    parser.add_argument("--diagnose-missing-pu", action="store_true",
                        help="Continue on identical unscored pairs without granting qualification")
    args = parser.parse_args()
    main(args.cli.resolve(),args.out.resolve(),args.diagnose_missing_pu)
