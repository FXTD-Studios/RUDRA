"""Evaluate the captured 16-bit video spool, keeping the SDR reconstruction fixed."""
import argparse
import hashlib
import json
from pathlib import Path
import time

import cv2
import numpy as np

from rudra.delivery.profiles import hlg_eotf
from tools.g13.isolate import errors, qualifies, raw
from tools.g13.paired_delivery import TRANSFERS, compare, d, decode, probe, stable_neighbours, subset
from tools.g13.video_capture import REG, N

SHAPE = (N, 720, 1280)
LUT = d.pq_to_nits(np.arange(65536)/65535.)


def spool_y(spool, target):
    y = np.empty(SHAPE)
    for i in range(N):
        bgr = cv2.imread(str(spool/f"{i:08d}.png"), cv2.IMREAD_UNCHANGED)
        if bgr is None or bgr.dtype != np.uint16 or bgr.shape != (*SHAPE[1:], 3):
            raise ValueError(spool)
        code = bgr[..., ::-1]
        y[i] = (LUT[code] if target == "hdr10" else hlg_eotf(code/65535., 1000)) @ d.W
    return y


def video_options(arm, params):
    if arm == "shipped":
        return ["-preset", "medium", "-crf", "12", "-x265-params", params]
    if arm == "lossless":
        return ["-preset", "medium", "-x265-params", params+":lossless=1"]
    if arm not in ("qp4", "qp1"):
        raise ValueError(arm)
    return ["-preset", "slow", "-x265-params", params+f":qp={arm[-1]}:psy-rd=0:psy-rdoq=0"]


def video_parts(spool, target):
    meta = json.loads(Path(str(spool)+".mp4.json").read_bytes())
    cmd = meta["encode_command"]
    tag = TRANSFERS[target][0]
    vf = (f"zscale=matrixin=gbr:transferin={tag}:primariesin=2020:rangein=full:"
          f"matrix=2020_ncl:transfer={tag}:primaries=2020:range=limited,format=yuv420p10le")
    params = "repeat-headers=1:colorprim=bt2020:transfer="+tag+":colormatrix=bt2020nc"
    if target == "hdr10":
        params = ("hdr-opt=1:"+params+":master-display=G(13250,34500)B(7500,3000)R(34000,16000)"
                  f"WP(15635,16450)L(10000000,50):max-cll={meta['max_cll']},{meta['max_fall']}")
    start = cmd.index("-preset")
    if cmd[cmd.index("-vf")+1] != vf or cmd[start:start+6] != video_options("shipped", params):
        raise ValueError("Unexpected video command")
    src = ["-copyts", "-framerate", "24", "-i", str(spool/"%08d.png"), "-vf", vf]
    tail = ["-tag:v", "hvc1", "-color_primaries", "bt2020", "-color_trc", tag,
            "-colorspace", "bt2020nc", "-color_range", "tv", "-fps_mode", "passthrough",
            "-frames:v", str(N), "-t", "0.375", "-avoid_negative_ts", "disabled",
            "-movflags", "+faststart+write_colr"]
    return src, params, tail


def encode(spool, target, out, key, ref, mask, log, arms=("shipped", "lossless", "qp4", "qp1"),
           options=video_options, prior=None):
    src, params, tail = video_parts(spool, target)
    feed = d.ff(src+["-pix_fmt", "yuv420p10le", "-f", "rawvideo", "-"], b"")
    if len(feed) != 3*ref.size:
        raise ValueError("Frame count")
    digest = hashlib.sha256(feed).hexdigest()
    base = None
    for arm in arms:
        movie = out/f"{key}_{arm}.mp4"
        before = time.perf_counter()
        d.ff(src+["-c:v", "libx265"]+options(arm, params)+tail+[str(movie)], b"")
        elapsed = time.perf_counter()-before
        output = raw(movie)
        if arm == "shipped" and output != raw(Path(str(spool)+".mp4")):
            raise ValueError("Shipped video replay mismatch "+key)
        if arm == "lossless" and output != feed:
            raise ValueError("Lossless YUV mismatch "+key)
        y = decode(movie, target, SHAPE)
        row = dict(key=key, arm=arm, bytes=movie.stat().st_size, seconds=elapsed,
                   feed=digest, decoded=hashlib.sha256(output).hexdigest(), rmse=errors(feed, output, SHAPE),
                   **compare(ref, y), neighbourhood=subset(mask, y))
        if arm == "shipped":
            base = row
            row["spool"] = compare(ref, spool_y(spool, target))
        if prior is not None:
            original = prior[key, "shipped"]
            if (digest != original["feed"] or row["still"] != original["still"]
                    or row["changing"] != original["changing"]
                    or row["neighbourhood"]["still"] != original["neighbourhood"]["still"]):
                raise ValueError("Changed feed or reference coverage "+key)
            if (key, arm) in prior and row["decoded"] != prior[key, arm]["decoded"]:
                raise ValueError("Changed baseline "+key)
        row["qualifies"] = qualifies(row, base)
        log.write(json.dumps(row)+"\n")
        log.flush()
        print(key, arm, row.get("p95"), row["qualifies"], flush=True)


def run(capture, out, registration=REG, **kwargs):
    out.mkdir()
    with (out/"scores.jsonl").open("x") as log:
        for name in json.loads(registration.read_bytes())["data"]:
            data = probe(capture/f"{name}_ffv1rgb16.mkv", "gbrp16le", "pc")
            rgb = LUT[np.frombuffer(data, "<u2").reshape(*SHAPE, 3)]
            ref = rgb @ d.W
            mask = stable_neighbours(rgb, ref)
            for target in TRANSFERS:
                key = name+"_"+target
                encode(capture/key, target, out, key, ref, mask, log, **kwargs)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("capture", type=Path)
    parser.add_argument("out", type=Path)
    run(**vars(parser.parse_args()))
