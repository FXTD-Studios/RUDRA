"""Test a bounded pre-encode luma correction on isolated temporal reversals."""
import argparse
from pathlib import Path
import subprocess
import numpy as np
from paired_proxy import prepare, finish
from preencode import g

N = 1920*1080


def correct(prev, cur, nxt, fmt):
    a, b, c = (f[:N].astype(np.int16) for f in (prev,cur,nxt))
    delta = a-b
    other = c-b
    limit = 4 if fmt == "hlg" else 6
    use = ((b > 64) & (b < (150 if fmt == "hlg" else 230)) &
           (abs(a-c) <= 1) & (abs(delta) <= limit) & (abs(other) <= limit) &
           (((delta >= 2) & (other >= 2)) | ((delta <= -2) & (other <= -2))))
    out = cur.copy()
    out[:N] = b + np.where(use,np.sign(delta),0)
    return out, int(use.sum())


def raw(stream,pixels=N):
    for _ in range(300):
        buf = stream.read(3*pixels)
        if len(buf) != 3*pixels:
            raise ValueError("Truncated feed")
        yield np.frombuffer(buf,"<u2")
    if stream.read(1):
        raise ValueError("Extra frames")


def run(root,fmt):
    master,feed,path,args,controls = prepare(root,fmt,"reverse21_tagged")
    args[args.index("-crf")+1] = "6"
    args[args.index("-x265-params")+1] += (
        ":vbv-maxrate=38000:vbv-bufsize=10000:level-idc=4.1:high-tier=1:pools=6")
    args[args.index("rgb48le")] = "yuv420p10le"
    tag = args[args.index("-color_trc")+1]
    args[args.index("-vf")+1] = f"setparams=range=limited:color_primaries=bt2020:color_trc={tag}:colorspace=bt2020nc"
    args.insert(1,"-noauto_conversion_filters")
    dec = ["ffmpeg","-v","error","-xerror","-i",feed,"-fps_mode","passthrough","-pix_fmt","yuv420p10le",
           "-f","rawvideo","-"]
    touched = 0
    with path.with_suffix(".log").open("w") as log, subprocess.Popen(
            dec,stdout=subprocess.PIPE,env=g.b0.cli_env()) as reader, subprocess.Popen(
            args,stdin=subprocess.PIPE,stderr=log,env=g.b0.cli_env()) as writer:
        frames = raw(reader.stdout)
        prev,cur = next(frames),next(frames)
        writer.stdin.write(prev.tobytes())
        for nxt in frames:
            out,count = correct(prev,cur,nxt,fmt)
            writer.stdin.write(out.tobytes())
            touched += count
            prev,cur = cur,nxt
        writer.stdin.write(cur.tobytes())
    if writer.returncode or reader.returncode:
        raise RuntimeError("Encode failed")
    finish(master,path,fmt,controls,changed_y=touched)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    args = parser.parse_args()
    for fmt in ("hlg","hdr10"):
        run(args.root.resolve(),fmt)
