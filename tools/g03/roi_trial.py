"""G03 test for x265 luma-based ROI allocation on a shared 10-bit source."""
import argparse
from pathlib import Path
import subprocess

from paired_proxy import prepare, finish
import numpy as np
from preencode import g
from scaling_trial import matrices


def regions(feed, fmt, *, band=None):
    lo, hi = (78,141) if fmt == "hlg" else (96,229)
    if band is not None:
        lo,hi = band
    cmd = ["ffmpeg","-v","error","-xerror","-i",feed,"-vf","extractplanes=y",
           "-fps_mode","passthrough","-f","rawvideo","-"]
    counts = np.zeros((68,120),np.int64)
    with subprocess.Popen(cmd,stdout=subprocess.PIPE,env=g.b0.cli_env()) as proc:
        for _ in range(300):
            y = np.frombuffer(proc.stdout.read(1920*1080*2),"<u2").reshape(1080,1920)
            keep = np.pad((y >= lo) & (y <= hi),((0,8),(0,0)))
            counts += keep.reshape(68,16,120,16).sum(axis=(1,3))
        if proc.stdout.read(1) or proc.wait():
            raise ValueError("Unexpected luma stream")
    counts[-1] *= 2
    return counts >= 300*256*.10


def filters(mask,offset=-20):
    for y,row in enumerate(mask):
        edges = np.flatnonzero(np.diff(np.pad(row.astype(int),1)))
        for left,right in edges.reshape(-1,2):
            yield f"addroi=x={16*left}:y={16*y}:w={16*(right-left)}:h={min(16,1080-16*y)}:qoffset={offset}/63"


def run(root, fmt):
    master, feed, path, args, controls = prepare(root, fmt, "roi18")
    matrix = path.with_suffix(".txt")
    matrix.write_text(chr(10).join(matrices())+chr(10))
    mask = regions(feed, fmt)
    args[args.index("-x265-params")+1] += (
        ":vbv-maxrate=38000:vbv-bufsize=10000:level-idc=4.1:high-tier=1:aq-mode=1:aq-strength=0.15:cutree=0:qg-size=16"
        ":psy-rd=0:psy-rdoq=0:pools=6:scaling-list="+matrix.relative_to(Path.cwd()).as_posix())
    graph = path.with_suffix(".vf")
    graph.write_text(",".join(filters(mask)))
    if not graph.stat().st_size:
        raise ValueError("Empty ROI")
    cmd = ["ffmpeg","-hide_banner","-v","warning","-xerror","-n","-noauto_conversion_filters",
           "-i",str(feed),"-map","0:v:0","-/filter:v",str(graph),*args[args.index("-c:v"):]]
    with path.with_suffix(".log").open("w") as log:
        subprocess.run(cmd,stderr=log,check=True,env=g.b0.cli_env())
    log = path.with_suffix(".log").read_text(errors="replace")
    if any(t in log.lower() for t in ("unknown option","unknown parameter","roi ignored","skipping roi","skipping regions")):
        raise ValueError(log)
    trace = subprocess.run(["ffmpeg","-v","info","-i",str(path),"-c:v","copy","-frames:v","1",
                            "-bsf:v","trace_headers","-f","null","-"],capture_output=True,check=True)
    fields = [line for line in trace.stderr.decode(errors="replace").splitlines() if "scaling_list" in line]
    path.with_suffix(".headers.txt").write_text(chr(10).join(fields))
    if not any("scaling_list_data_present_flag" in line and line.endswith("= 1") for line in fields):
        raise ValueError("Missing scaling list")
    finish(master, path, fmt, controls, roi_blocks=int(mask.sum()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    args = parser.parse_args()
    for fmt in ("hlg", "hdr10"):
        run(args.root.resolve(), fmt)
