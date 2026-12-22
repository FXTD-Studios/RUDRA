"""G03 diagnostic: symmetric five-frame luma consensus before HEVC."""
import argparse
from collections import deque
from pathlib import Path
import subprocess

import cv2
import numpy as np
from paired_proxy import prepare, finish
from preencode import g
from reversal_trial import N, raw


def correct(window,fmt):
    current = window[2]
    frame = current[:N].reshape(1080,1920)
    low, high = (65,150) if fmt == "hlg" else (65,230)
    cap = 3 if fmt == "hlg" else 5
    total = frame.astype(np.int32)
    count = np.ones(frame.shape,np.uint8)
    for j in (0,1,3,4):
        other = window[j][:N].reshape(frame.shape)
        diff = cv2.absdiff(frame,other)
        # Decline nonlocal motion or a shot change. Never blend into black.
        use = ((diff <= cap) & (other >= low) &
               (cv2.blur(diff,(5,5)) <= cap))
        total += other*use
        count += use
    out = current.copy()
    avg = ((total+count//2)//count).astype(np.uint16)
    use = (frame >= low) & (frame < high) & (count >= 4)
    out[:N] = np.where(use,avg,frame).ravel()
    return out,int(np.count_nonzero(out[:N] != current[:N]))


def filtered(frames,fmt,correction=correct,*,radius=2,cuts=()):
    """Cuts are zero-based indices of the first frame in each new shot."""
    boundaries = set(cuts)
    window = deque(maxlen=2*radius+1)
    def tail():
        yield from ((frame,0) for frame in list(window)[max(radius,len(window)-radius):])
    for index,frame in enumerate(frames):
        if index in boundaries:
            yield from tail()
            window.clear()
        window.append(frame)
        if len(window) <= radius:
            yield frame,0
        if len(window) == window.maxlen:
            yield correction(window,fmt)
    yield from tail()


def run(root,fmt,correction=correct,label="consensus23",*,radius=2):
    master,feed,path,args,controls = prepare(root,fmt,label)
    touched = encode_filtered(feed,path,args,fmt,correction,radius=radius)
    finish(master,path,fmt,controls,changed_y=touched)


def encode_filtered(feed,path,args,fmt,correction,*,uhd=False,radius=2,cuts=(),fine=False,deblock=False,crf=4):
    budget = "120000:vbv-bufsize=32000:level-idc=5.1" if uhd else "38000:vbv-bufsize=10000:level-idc=4.1"
    if not fine:
        args[args.index("-x265-params")+1] += ":vbv-maxrate="+budget+":high-tier=1:pools=6"
    else:
        from small_transform import configure
        configure(args,path,True,uhd=uhd,deblock=deblock)
    args[args.index("-crf")+1] = str(crf)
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
        for out,count in filtered(raw(reader.stdout,4*N if uhd else N),fmt,correction,radius=radius,cuts=cuts):
            writer.stdin.write(out.tobytes())
            touched += count
    if writer.returncode or reader.returncode:
        raise RuntimeError("Encode failed")
    return touched


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    args = parser.parse_args()
    for fmt in ("hlg","hdr10"):
        run(args.root.resolve(),fmt)
