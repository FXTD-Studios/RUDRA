"""Separate the 10-bit conversion from HEVC using an uncompressed YUV round trip."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np
import dither_trial as trial
from dither_trial import g


def sample_masks(master):
    previous = None
    masks = []
    for frame in g.frames(master, 1920, 1080):
        light = g.to_nits(frame, "pq").ravel()
        if previous is not None:
            ok = ((light >= g.LOW) & (light <= g.HIGH) &
                  (previous >= g.LOW) & (previous <= g.HIGH))
            ok[ok] = abs(np.log2(light[ok])-np.log2(previous[ok])) <= g.STILL
            masks.append(np.flatnonzero(ok).astype(np.int32))
        previous = light
    if len(masks) != g.FRAME_COUNT-1:
        raise ValueError("Bad master length")
    return masks


def score(path, masks, fmt):
    hist = np.zeros(4000, dtype=np.int64)
    prev = None
    vf = "scale=in_color_matrix=bt2020:in_range=tv:out_range=full"
    frames = g.frames(path, 1920, 1080, vf)
    for i, frame in enumerate(frames):
        current = frame.reshape(-1, 3)
        if prev is not None:
            def log_y(x):
                light = g.to_nits(x[masks[i-1]], "hlg" if fmt == "hlg" else "pq")
                return np.log2(np.maximum(light, g.FLOOR))
            d = abs(log_y(current)-log_y(prev))
            hist += np.histogram(np.minimum(d,4-1e-6), bins=4000, range=(0,4))[0]
        prev = current
    if i+1 != g.FRAME_COUNT or hist.sum() < g.SUPPORT:
        raise ValueError("Invalid support")
    return dict(pairs=int(hist.sum()), p95=round(float(np.searchsorted(hist.cumsum(), .95*hist.sum())+1)*.001,3))


def run(root, masks, fmt):
    key = "m480_hd"
    master = root/(key+".master.mkv")
    native = json.loads((root/f"{key}.{fmt}.score.json").read_text())
    check = score(root/f"{key}.{fmt}.mp4", masks, fmt)
    if any(check[k] != native[k] for k in check):
        raise ValueError("Scorer mismatch")
    print(fmt, "native matched", check, flush=True)
    with tempfile.TemporaryDirectory() as tmp:
        pix = ["yuv420p10le", "yuv444p10le", "yuv444p16le"]
        cmd = trial.arguments(fmt, "fixed", Path(tmp)/"unused.mp4", "60000/1001", 0, 0)
        vf = cmd[cmd.index("-vf")+1]
        cmd = cmd[:cmd.index("-an")]
        for p in pix:
            cmd += ["-map", "0:v", "-vf", vf.replace("yuv420p10le", p), "-c:v", "rawvideo",
                    "-threads", "2", "-fps_mode", "passthrough", str(Path(tmp)/(p+".nut"))]
        with subprocess.Popen(cmd, stdin=subprocess.PIPE, env=g.b0.cli_env()) as proc:
            for frame in g.frames(master, 1920, 1080):
                codes = trial.signal(frame, fmt)
                proc.stdin.write((np.clip(codes,0,1)*65535 + .5).astype("<u2").tobytes())
        if proc.returncode:
            raise RuntimeError(proc.returncode)
        results = {"native":check}
        for p in pix:
            path = Path(tmp)/(p+".nut")
            if g.probe(path)["pix_fmt"] != p:
                raise ValueError("Unexpected pixel format")
            results[p] = score(path, masks, fmt)
            print(fmt, p, results[p], flush=True)
        (root/f"{key}.{fmt}.preencode.json").write_text(json.dumps(results,indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    args = parser.parse_args()
    masks = sample_masks(args.root/"m480_hd.master.mkv")
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(lambda fmt: run(args.root, masks, fmt), ("hdr10","hlg")))
