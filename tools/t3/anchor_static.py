"""Independent synthetic static islands with nearby motion at three rates."""
import argparse
import json
from pathlib import Path

import cv2
import numpy as np

from tools.t3.anchored_toe import toe, lift, correct, ShadowHistory

CODES = (12, 24, 36, 96, 210, 255)
ROI = (slice(284, 324), slice(40, 600))


def patch(index):
    x = 12+104*index
    return slice(24,96), slice(x+12,x+84)


def chart(i):
    img = np.full((360,640), 72, np.uint8)
    for j, code in enumerate(CODES):
        x = 12+104*j
        img[12:108, x:x+96] = code
    img[120:260] = np.linspace(35, 182, 640).astype(np.uint8)
    x = 12+11*i
    img[120:260, x:x+96] = 255
    img[272:336] = 13
    img[272:336, x:x+72] = 28
    return np.repeat(img[..., None], 3, axis=-1)


def stats(y):
    if not np.all(np.isfinite(y)) or np.any(y <= 0):
        raise ValueError("Invalid static luminance")
    change = abs(np.diff(np.log2(y), axis=0))
    p95 = float(np.quantile(change,.95))
    return dict(pairs=change.size, p95=p95, passed=change.size >= 1000 and p95 <= .10)


def measure(out, rate, frames):
    folder = out/str(rate)
    folder.mkdir()
    movie = folder/"control.mkv"
    toe.screen.ffmpeg(["-f","rawvideo","-pix_fmt","rgb24","-s","640x360","-r",str(rate),
                       "-i","-","-vf","scale=out_color_matrix=bt709:out_range=tv","-c:v","ffv1",
                       "-pix_fmt","yuv420p","-color_primaries","bt709","-color_trc","bt709",
                       "-colorspace","bt709","-color_range","tv",str(movie)], frames.tobytes())
    toe.screen.render(out,(str(rate),"control",toe.DEFAULT))
    master = folder/f"control_{toe.DEFAULT}.mkv"
    meta = json.loads(master.with_suffix(".part.mkv.json").read_bytes())
    if (float(meta["timing"]["fps"]) != rate or meta["timing"]["frames"] != len(frames)
            or meta["temporal_smoothing"] != .25 or meta["source_curve"] != toe.DEFAULT):
        raise ValueError("Timing or grade mismatch")
    codes = toe.decoded(movie,frames.shape)
    rgb = toe.screen.decode(master,frames.shape)
    cuts = meta["scene_cuts"]
    history = ShadowHistory()
    changes = delays = protected = 0
    values = []
    for i,(x,c) in enumerate(zip(rgb,codes,strict=True)):
        peak = c.max(-1)/257.
        new = correct(x,c,history,i in cuts)
        safe = (peak >= 40) | (peak == 0)
        protected += int((safe & np.any(new != x,axis=-1)).sum())
        if i:
            change = np.any(c[ROI] != codes[i-1][ROI],axis=-1)
            instant = toe.requantize(x[ROI],lift(x[ROI],peak[ROI]))
            changes += int(change.sum())
            delays += int((change & np.any(instant != new[ROI],axis=-1)).sum())
        values.append(np.stack([x @ toe.sc.W2020, new @ toe.sc.W2020]))
    values = np.stack(values)
    regions = {}
    for j,code in enumerate(CODES):
        h,w = patch(j)
        if not np.all(codes[:,h,w] == codes[0,h,w]):
            raise ValueError("Static source changed")
        regions[str(code)] = {k:stats(values[:,n,h,w]) for n,k in enumerate(("shipped","candidate"))}
    crossing = bool(np.ptp(codes[:,300,320,0]) > 0)
    passed = (crossing and changes > 0 and delays == protected == 0 and not any(cuts)
              and all(m["passed"] for pair in regions.values() for m in pair.values()))
    return dict(rate=rate, regions=regions, changes=changes, delays=delays, protected=protected,
                crossing=crossing, cuts=cuts, passed=passed)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    out = parser.parse_args().out.resolve()
    if toe.screen.digest(toe.sc.b0.CLI) != json.loads(toe.REG.read_bytes())["cli"]:
        raise ValueError("CLI changed")
    out.mkdir()
    cv2.setNumThreads(1)
    toe.screen.dump(out/(toe.DEFAULT+".json"),dict(analytic=True,source_curve=toe.DEFAULT))
    frames = np.stack([chart(i) for i in range(48)])
    with (out/"results.jsonl").open("x") as f:
        for fps in (24,30,60):
            result = measure(out,fps,frames)
            print(json.dumps(result,allow_nan=False),file=f,flush=True)
            print(fps,result["passed"],flush=True)
