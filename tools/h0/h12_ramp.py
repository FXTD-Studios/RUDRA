"""Synthetic single-ramp diagnostic at the frozen H11 matched gain requests."""
import argparse
import json
from pathlib import Path

import numpy as np

from tools.h0.h12_motion import history, h, shot, prev
from tools.h0 import dev_screen as screen

REG = prev.ROOT/"configs/experiments/h12_neutral_ramp_1_5.json"


def ramp():
    x = np.repeat(np.arange(256,dtype=np.uint8),8)
    return np.broadcast_to(x[None,None,:,None],(3,128,2048,3)).copy()


def inspect(base,codes,gain,transform=None):
    out = shot.apply(base,prev.weight(codes),gain) if transform is None else transform(base,codes,gain)
    if not np.array_equal(out[:166],base[:166]) or (gain==0 and not np.array_equal(out,base)):
        raise ValueError("Protected samples changed")
    a,b = base @ h.W,out @ h.W
    steps = np.diff(codes.max(-1).astype(float))
    rising = (steps>0) & (np.arange(255)>=165)
    eligible = rising & (np.diff(a)>=0)
    if eligible.sum()<60 or min(a[165:].min(),b[165:].min())<=0:
        raise ValueError("Insufficient ramp support")
    drop = -np.diff(np.log2(np.maximum(b,.005)))
    idx = np.flatnonzero(eligible & (np.diff(b)<0))
    worst = int(idx[np.argmax(drop[idx])]) if idx.size else None
    return dict(gain=gain,eligible=int(eligible.sum()),shipped_drops=int((rising & ~eligible).sum()),
                drops=idx.tolist(),above_limit=int((drop[idx]>.10).sum()),
                ending_by_230=int((idx<230).sum()),ending_after_230=int((idx>=230).sum()),
                worst_start=worst,worst_drop=float(drop[worst]) if worst is not None else 0.,
                passed=not bool(idx.size),y=b.tolist())


def run(out):
    if screen.digest(h.sc.b0.CLI)!=json.loads(REG.read_bytes())["cli"]:
        raise ValueError("CLI changed")
    frames = ramp()
    (out/"chart").mkdir(parents=True,exist_ok=False)
    src = out/"chart"/"ramp.mkv"
    screen.dump(out/(screen.DEFAULT+".json"),dict(analytic=True,source_curve=screen.DEFAULT))
    screen.ffmpeg(["-f","rawvideo","-pix_fmt","rgb24","-s","2048x128","-r","24","-i","-",
                   "-vf","scale=out_color_matrix=bt709:out_range=tv","-c:v","ffv1",
                   "-pix_fmt","yuv420p","-color_primaries","bt709","-color_trc","bt709",
                   "-colorspace","bt709","-color_range","tv",str(src)],frames.tobytes())
    screen.render(out,("chart","ramp",screen.DEFAULT))
    movie = out/"chart"/f"ramp_{screen.DEFAULT}.mkv"
    meta = json.loads(movie.with_suffix(".part.mkv.json").read_bytes())
    if (meta["source_curve"],meta["temporal_smoothing"],meta["mastering_peak_nits"])!=(screen.DEFAULT,.25,1000):
        raise ValueError("Unexpected settings")
    codes = h.decoded(src,frames.shape)[-1,64,4::8]
    base = screen.decode(movie,frames.shape)[-1,64,4::8]
    rows = []
    for name,record in history().items():
        gain = record["gains"]["known"]["gain"]
        if gain is not None and record["shipped"]["motion_pairs"]>=1000:
            rows.append(dict(clip=name,**inspect(base,codes,gain)))
    if len(rows)!=14:
        raise ValueError("Panel mismatch")
    result = dict(control=inspect(base,codes,0.),rows=rows,passed=all(r["passed"] for r in rows),
                  input_hash=screen.digest(src),output_hash=screen.digest(movie))
    screen.dump(out/"result.json",result)
    print(result["passed"],sum(not r["passed"] for r in rows))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    run(parser.parse_args().out.resolve())
