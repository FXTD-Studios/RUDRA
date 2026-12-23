"""Read-only amendment 1 measurement on already rendered synthetic FFV1 triplets."""
import argparse
import hashlib
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess

import numpy as np

from tools.t3 import smoothing_check as sc

LUT = sc.b0.pq_to_nits(np.arange(65536, dtype=np.float64) / 65535.)
VARIANTS = {"shipped": .25, "ts05": .5, "ts1": 1.}


def measure(path):
    clip, v, _ = path.name.rsplit(".", 2)
    key = next(k for k in sc.SYNTH if clip.endswith("_" + k))
    meta = json.loads(path.with_suffix(".part.mkv.json").read_bytes())
    if (meta["temporal_smoothing"] != VARIANTS[v] or meta["timing"]["frames"] != 96
            or float(meta["timing"]["fps"]) != 24 or meta["delivery_format"] != "ffv1rgb16"
            or Path(meta["source"]).name != clip + ".sdr.mkv"):
        raise ValueError(f"Registration mismatch {path}")
    info = json.loads(subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", "v:0",
                       "-show_streams", "-of", "json", str(path)], timeout=30))["streams"][0]
    if (info["pix_fmt"], info["color_transfer"], info["color_primaries"]) != ("gbrp16le", "smpte2084", "bt2020"):
        raise ValueError(f"Unexpected encoded format {path}")
    h, w = info["height"], info["width"]
    series = []
    cmd = ["ffmpeg", "-nostdin", "-v", "error", "-threads", "2", "-i", str(path),
           "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"]
    with subprocess.Popen(cmd, stdout=subprocess.PIPE) as proc:
        while raw := proc.stdout.read(h*w*6):
            rgb = np.frombuffer(raw, "<u2").reshape(h, w, 3)
            series.append(sc.mean_log_lum(LUT[rgb]))
    if proc.returncode or len(series) != 96 or not np.isfinite(series).all():
        raise ValueError(f"Incomplete decode {path}")
    lag = sc.settle_lag(np.array(series), sc.change_end(sc.SYNTH[key][0]), .01)
    with path.open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    return dict(kind="synth", clip=clip, key=key, variant=v, n=96, tol=.01, lag=lag,
                series=[round(x, 4) for x in series], sha256=digest)


def main(folder, output):
    prior = {}
    with (folder / "smoothing_check.jsonl").open(encoding="utf8") as f:
        for line in f:
            if not line.startswith('{"kind": "synth", "clip": "synth96_'):
                continue
            row = json.loads(line)
            prior[row["clip"], row["variant"]] = row
    clips = sorted(p.name[:-8] for p in folder.glob("synth96_*.sdr.mkv"))
    if len(clips) != 18 or any("tears" in c.lower() for c in clips):
        raise ValueError("Unexpected synthetic clip selection")
    jobs = [folder / f"{c}.{v}.mkv" for c in clips for v in VARIANTS]
    rows = []
    with ThreadPoolExecutor(3) as pool:
        for row in pool.map(measure, jobs):
            old = prior.get((row["clip"], row["variant"]))
            if old and (old["series"] != row["series"] or old["lag"] != row["lag"]):
                raise ValueError("Historical measurement changed: " + row["clip"])
            rows.append(row)
            print(len(rows), row["clip"], row["variant"], row["lag"], flush=True)
    if len(prior) != 5 or not prior.keys() <= {(r["clip"], r["variant"]) for r in rows}:
        raise ValueError("Unexpected prior evidence")
    lags = {v: {r["clip"]: r["lag"] for r in rows if r["variant"] == v} for v in VARIANTS}
    diffs = {v: {c: lags[v][c] - lags["shipped"][c] for c in clips} for v in ("ts05", "ts1")}
    failed = {v: {c: d for c, d in ds.items() if d > 2} for v, ds in diffs.items()}
    with output.open("x", encoding="utf8") as f:
        json.dump(dict(extra_frames=diffs, failed=failed, gaps=sc.lag_gaps(rows, 96), rows=rows), f, indent=1)
    print(failed)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("folder", type=Path)
    parser.add_argument("output", type=Path)
    a = parser.parse_args()
    main(a.folder, a.output)
