"""G03 matched PQ16-master proxy. Never substitutes for the native CLI release run."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import time

import numpy as np

import long_check as g
from tools.step15_clean import tpdf
from rudra.delivery.profiles import hlg_oetf

LUT = g.b0.pq_to_nits(np.arange(65536)/65535.)
ARMS = ("moving", "fixed", "fixed_capped")


def signal(pq, fmt):
    if fmt == "hdr10":
        return pq.astype(np.float32)/65535
    display = LUT[pq]/1000
    light = display @ g.W2020
    scene = display * (np.maximum(light, 1e-12)**(-1/6))[..., None]
    scene /= np.maximum(scene.max(-1, keepdims=True), 1.)
    return hlg_oetf(scene).astype(np.float32)


def dither(code, noise):
    value = np.clip(code + noise[..., None]/876., 0, 1).astype(np.float32)
    return (value*65535 + .5).astype("<u2")


def arguments(fmt, arm, path, rate, cll, fall):
    tag = "smpte2084" if fmt == "hdr10" else "arib-std-b67"
    vf = (f"zscale=matrixin=gbr:transferin={tag}:primariesin=2020:rangein=full:"
          f"matrix=2020_ncl:transfer={tag}:primaries=2020:range=limited,format=yuv420p10le")
    params = f"repeat-headers=1:colorprim=bt2020:transfer={tag}:colormatrix=bt2020nc"
    if fmt == "hdr10":
        params = ("hdr-opt=1:"+params+":master-display=G(8500,39850)B(6550,2300)R(35400,14600)"
                  f"WP(15635,16450)L(10000000,50):max-cll={cll},{fall}")
    preset, crf = "medium", "12"
    if arm == "fixed_capped":
        # x265 constant QP bypasses VBV. Explicit CRF with headroom for a sliding window.
        params += ":psy-rd=0:psy-rdoq=0:vbv-maxrate=38000:vbv-bufsize=10000:level-idc=4.1:high-tier=1"
        preset, crf = "slow", "1"
    return ["ffmpeg", "-v", "error", "-xerror", "-n", "-f", "rawvideo", "-pix_fmt", "rgb48le",
            "-s", "1920x1080", "-framerate", rate, "-i", "-", "-an", "-vf", vf,
            "-c:v", "libx265", "-preset", preset, "-crf", crf, "-x265-params", params, "-tag:v", "hvc1",
            "-color_primaries", "bt2020", "-color_trc", tag, "-colorspace", "bt2020nc",
            "-color_range", "tv", "-fps_mode", "passthrough", "-movflags", "+faststart+write_colr", str(path)]


def encode(root, key, fmt, arm):
    master = root/(key+".master.mkv")
    g.validate_native(master, key, "master")
    out = root/"proxy"
    out.mkdir(exist_ok=True)
    path = out/f"{key}.{fmt}_{arm}.mp4"
    meta = json.loads(Path(str(master)+".json").read_text())
    command = arguments(fmt, arm, path, g.probe(master)["rate"], meta["max_cll"], meta["max_fall"])
    noise = tpdf((1080,1920), 0)
    start = time.perf_counter()
    count = 0
    with path.with_suffix(".log").open("w") as log, subprocess.Popen(
            command, stdin=subprocess.PIPE, stderr=log, env=g.b0.cli_env()) as proc:
        for i, pq in enumerate(g.frames(master, 1920, 1080)):
            if arm == "moving" and i:
                noise = tpdf(pq.shape[:2], i)
            proc.stdin.write(dither(signal(pq, fmt), noise).tobytes())
            count += 1
    if proc.returncode or count != g.FRAME_COUNT:
        raise RuntimeError((path, proc.returncode, count))
    elapsed = time.perf_counter()-start
    result = g.score_files(master, path, key, fmt+"_"+arm, dict(wall_s=elapsed, bytes=path.stat().st_size))
    result["proxy"] = True
    path.with_suffix(".json").write_text(json.dumps(result, indent=2))
    print(path.name, result["frames"], result["p95"], result["peak_1s_mbps"], result["level"], flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("key", choices=[k for k,_ in g.sources(Path()) if k.endswith("_hd")])
    parser.add_argument("--arms", nargs="+", choices=ARMS, default=ARMS)
    args = parser.parse_args()
    g.validate_excerpt(args.root/(args.key+".sdr.mkv"), "hd")
    with ThreadPoolExecutor(max_workers=2) as pool:
        for arm in args.arms:
            list(pool.map(lambda fmt: encode(args.root, args.key, fmt, arm), ("hdr10", "hlg")))
