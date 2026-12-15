"""Run registered G13 short synthetic pairs in a fresh output directory."""
import hashlib
import json
from statistics import median
from pathlib import Path
import subprocess
import sys
import time

def run(binaries, grade, out):
    out.mkdir(parents=True, exist_ok=False)
    programs = dict(A=binaries / "base.exe", B=binaries / "new.exe")
    rows = []
    for size, order in [("1920x1080", "ABBAAB"), ("3840x2160", "BA")]:
        src = out / (size + ".mkv")
        subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", f"testsrc2=size={size}:rate=24",
                        "-frames:v", "2", "-c:v", "ffv1", "-colorspace", "bt709", "-color_trc", "bt709",
                        "-color_primaries", "bt709", src], check=True)
        for i, arm in enumerate(order):
            dst = out / f"{size}_{i}{arm}.mkv"
            cmd = [programs[arm], "video", "-", src, "--output", dst, "--format", "ffv1rgb16",
                   "--grade", grade, "--input-transfer", "rec709", "--input-primaries", "rec709",
                   "--dynamic-metadata", "off"]
            start = time.perf_counter()
            subprocess.run(cmd, stdout=subprocess.DEVNULL, check=True)
            seconds = time.perf_counter() - start
            raw = subprocess.check_output(["ffmpeg", "-v", "error", "-i", dst, "-pix_fmt", "rgb48le",
                                           "-f", "rawvideo", "-"])
            tags = subprocess.check_output(["ffprobe", "-v", "error", "-show_entries",
                                             "stream=pix_fmt,color_space,color_range,color_primaries,color_transfer", dst])
            frame = 6 * int(size.split("x")[0]) * int(size.split("x")[1])
            if len(raw) != frame * 2:
                raise ValueError("Expected two frames")
            rows.append(dict(size=size, arm=arm, seconds=seconds, file=dst.name, tags=tags.decode(),
                             sha256=hashlib.sha256(raw).hexdigest()))
            print(dst.name, seconds, flush=True)
            (out / "times.json").write_text(json.dumps(rows, indent=2))
    verify(out)


def verify(out):
    rows = json.loads((out / "times.json").read_text())
    summary = {}
    for size, order, limit in [("1920x1080", "ABBAAB", .90), ("3840x2160", "BA", 1.)]:
        group = [r for r in rows if r["size"] == size]
        if "".join(r["arm"] for r in group) != order:
            raise ValueError("Incomplete or reordered runs")
        stats = []
        for row in group:
            sidecar = json.loads((out / (row["file"] + ".json")).read_text())
            stats.append([row["sha256"], row["tags"], sidecar["scene_cuts"],
                          sidecar["max_cll"], sidecar["max_fall"], sidecar["frames"]])
        a, b = [median(r["seconds"] for r in group if r["arm"] == arm) for arm in "AB"]
        summary[size] = dict(baseline=a, candidate=b, reduction=1-b/a,
                             parity=all(s == stats[0] for s in stats), timing_pass=b <= a*limit,
                             cuts=stats[0][2], max_cll=stats[0][3], max_fall=stats[0][4])
    (out / "checks.json").write_text(json.dumps(summary, indent=2))
    print(summary)

if __name__ == "__main__":
    run(*map(Path, sys.argv[1:]))
