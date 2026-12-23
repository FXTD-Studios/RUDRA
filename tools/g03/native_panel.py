"""Audit the selected G03 native development outputs without altering the originals."""
import argparse
import hashlib
import json
from pathlib import Path

from native_validation import controls, read, g, failures


def review(root,key,fmt,series,quality):
    path = root/series/f"{key}.{fmt}.{quality}.mp4"
    score = read(path.with_suffix(".score.json"))
    report = read(Path(str(path)+".json"))
    qc = report["qc"]
    if (not qc["passed"] or not qc["decoded_without_errors"] or qc["video_frames"]!=300 or
        report["hevc_quality"]!=quality or Path(report["source"]).resolve()!=root/f"{key}.sdr.mkv" or
        (score["key"],score["fmt"],score["quality"])!=(key,fmt,quality)):
        raise ValueError(f"Wrong native output {path}")
    g.validate_native(path,key,fmt)
    info = g.probe(path)
    rates = g.bitrate(info["packets"])
    if (any(score[k]!=v for k,v in rates.items()) or score["tier"]!=info["tier"] or
        score["level"]!=info["level"]/30):
        raise ValueError(f"Unexpected delivery properties {path}")
    if (len(score["frames"])!=299 or len(score["bins"])!=7 or
        [sum(column) for column in zip(*score["bins"])]!=score["totals"] or
        [sum(row[j] for row in score["frames"]) for j in (1,2)]!=score["totals"][:2]):
        raise ValueError(f"Inconsistent pair counts {path}")
    refs = controls(root,key,fmt)
    rejected = failures(score,refs,uhd=key.endswith("_uhd"))
    for i,name in enumerate(("Y","Cb","Cr")):
        if score["rmse"][i]>min(r["rmse"][i] for r in refs):
            rejected.append("rmse_"+name)
    if rejected!=score["failures"]:
        raise ValueError(f"Inconsistent verdict {path}")
    with path.open("rb") as f:
        digest = hashlib.file_digest(f,"sha256").hexdigest()
    return dict(movie=str(path.relative_to(root)),sha256=digest,baseline=refs[0]["p95"],
                **{k:v for k,v in score.items() if k not in ("frames","bins")})


def main(root,dark_series,out):
    rows = []
    for size in ("hd","uhd"):
        for start in (60,330,480):
            key = f"m{start:03d}_{size}"
            for fmt in ("hdr10","hlg"):
                dark = key=="m480_uhd" and fmt=="hlg"
                series = dark_series if dark else "native82" if size=="hd" and fmt=="hdr10" else "native81"
                rows.append(review(root,key,fmt,series,"g03-dark" if dark else "g03"))
    passed = sum(not r["failures"] for r in rows)
    with out.open("x") as f:
        json.dump(dict(development_only=True,passed=passed,comparisons=rows),f,indent=2)
    print(passed,"of",len(rows),"passed")
    if passed!=12:
        raise SystemExit(1)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("dark_series")
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    main(args.root.resolve(),args.dark_series,args.out)
