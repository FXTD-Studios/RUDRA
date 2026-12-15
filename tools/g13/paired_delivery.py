"""G03 paired native delivery. Run as python -m tools.g13.paired_delivery CLI DEV_DIR NEW_DIR."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

import cv2
import numpy as np

from rudra.delivery.profiles import hlg_eotf
from tools.g13.natural_pq import compare, probe
from tools.h0 import delivery as d

REG = d.ROOT / "configs/experiments/g03_paired_delivery_1_5.json"
TRANSFERS = {"hdr10": ("smpte2084", "16"), "hlg": ("arib-std-b67", "18")}


def log_y(y):
    return np.log2(np.maximum(y, .005))


def chart():
    stops = np.r_[np.zeros(8), np.arange(1, 9), np.arange(7, -1, -1), np.zeros(8)] / 8
    colours = np.array([[1., 1., 1.], [1.3, .85, .5], [.6, 1., 1.6]])
    colours /= (colours @ d.W)[:, None]
    rows = colours[np.repeat(np.arange(3), [40, 48, 40])]
    levels = np.repeat([.1, .5, 2., 5.], 64)
    return (np.exp2(stops[:, None, None, None]) * rows[None, :, None, :] *
            levels[None, None, :, None]).astype(np.float32)


def patches(ref, y):
    rows = []
    for cy in (20, 64, 108):
        for cx in (32, 96, 160, 224):
            roi = np.s_[:, cy-8:cy+8, cx-8:cx+8]
            base, test = log_y(ref[roi]), log_y(y[roi])
            truth = np.diff(base[:, 0, 0])
            delta = np.diff(test, axis=0)
            flat = np.abs(truth) <= .01
            still = float(np.percentile(np.abs(delta[flat]), 95))
            level = float(np.percentile(np.abs(test-base), 95))
            step = float(np.max(np.abs(np.median(delta[~flat], axis=(1, 2))-truth[~flat])))
            ok = still <= .10 and level <= .15 and step <= .10
            rows.append(dict(x=cx, y=cy, still=still, level=level, step=step, result="PASS" if ok else "FAIL"))
    return rows


def stable_neighbours(rgb, ref):
    masks = []
    kernel = np.ones((3, 3), np.uint8)
    prev = log_y(rgb[0])
    for i in range(1, len(rgb)):
        cur = log_y(rgb[i])
        same = np.all(np.abs(cur-prev) <= .01, axis=-1)
        valid = cv2.erode(same.astype(np.uint8), kernel, borderType=cv2.BORDER_CONSTANT, borderValue=0)
        masks.append(valid.astype(bool))
        prev = cur
    eligible = (ref >= .05) & (ref <= 10)
    return np.stack(masks) & eligible[1:] & eligible[:-1] & (np.abs(np.diff(log_y(ref), axis=0)) <= .01)


def subset(mask, y):
    n = int(mask.sum())
    p = float(np.percentile(np.abs(np.diff(log_y(y), axis=0)[mask]), 95)) if n >= 1000 else None
    return dict(still=n, p95=p, result="NOT_MEASURED" if p is None else "PASS" if p <= .10 else "FAIL")


def decode(movie, target, shape):
    n, h, w = shape
    tag, transfer = TRANSFERS[target]
    meta = json.loads(subprocess.check_output([
        "ffprobe", "-v", "error", "-select_streams", "v:0", "-show_streams", "-of", "json", str(movie)
    ], timeout=30))["streams"][0]
    for key, value in dict(width=w, height=h, avg_frame_rate="24/1", pix_fmt="yuv420p10le",
                           color_range="tv", color_primaries="bt2020", color_space="bt2020nc",
                           color_transfer=tag, codec_name="hevc").items():
        if meta.get(key) != value:
            raise ValueError((movie, key, meta.get(key), value))
    vf = (f"zscale=matrixin=2020_ncl:transferin={transfer}:primariesin=2020:rangein=limited:"
          f"matrix=gbr:transfer={transfer}:primaries=2020:range=full,format=gbrp16le,format=rgb48le")
    data = d.ff(["-i", str(movie), "-map", "0:v:0", "-fps_mode", "passthrough", "-vf", vf,
                 "-pix_fmt", "rgb48le", "-f", "rawvideo", "-"], b"")
    code = np.frombuffer(data, "<u2").reshape(n, h, w, 3)
    if target == "hdr10":
        lut = d.pq_to_nits(np.arange(65536)/65535.)
        y = np.stack([lut[f] @ d.W for f in code])
    else:
        y = np.stack([hlg_eotf(f/65535., 1000) @ d.W for f in code])
    if not np.isfinite(y).all():
        raise ValueError("Nonfinite display light")
    return y


def pair(cli, out, name, rgb, log):
    frames = out / name
    frames.mkdir()
    for i, f in enumerate(rgb):
        np.save(frames/f"{i:03d}.npy", f.astype(np.float32))
    ref = rgb @ d.W
    control = name == "fade"
    mask = None if control else stable_neighbours(rgb, ref)
    previous = None
    for target in TRANSFERS:
        dst = out / f"{name}_{target}"
        result = json.loads(subprocess.check_output([
            str(cli), "deliver", str(frames), "--target", target, "--output", str(dst),
            "--strict-colour", "--source-space", "rec2020", "--nits-scale", "1", "--fps", "24",
            "--peak-nits", "1000", "--qa-report", "on"], timeout=240))
        movie = Path(result["file"])
        qa = json.loads(Path(f"{dst}_qa.json").read_bytes())
        render = qa["render"]
        digest = hashlib.sha256(movie.read_bytes()).hexdigest()
        if (render["measurement_stage"] != "linear_pre_encode" or render["frames"] != len(rgb)
                or result["frames"] != len(rgb) or render["sha256"] != digest):
            raise ValueError("Render provenance mismatch")
        light = [f["maxrgb_nits"] for f in qa["frames"]]
        y = decode(movie, target, ref.shape)
        if control:
            details = patches(ref, y)
            score = dict(patches=details, result="PASS" if all(p["result"] == "PASS" for p in details) else "FAIL")
        else:
            score = dict(**compare(ref, y), neighbourhood=subset(mask, y))
        identity = (light, score.get("still"), score.get("changing"))
        if len(light) != len(rgb) or (previous is not None and identity != previous):
            raise ValueError("Mismatched arms")
        previous = identity
        log.write(json.dumps(dict(clip=name, target=target, digest=digest, **score))+"\n")
        log.flush()
        print(name, target, score["result"], score.get("p95"), flush=True)


def run(cli, folder, out):
    out.mkdir()
    lut = d.pq_to_nits(np.arange(65536)/65535.)
    with (out/"scores.jsonl").open("x") as log:
        pair(cli, out, "fade", chart(), log)
        for name in json.loads(REG.read_bytes())["clips"]:
            raw = probe(folder/f"tif_{name}_4k_0-8_1.shipped.mkv", "gbrp16le", "pc")
            pair(cli, out, name, lut[np.frombuffer(raw, "<u2").reshape(9, 720, 1280, 3)], log)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for arg in ("cli", "folder", "out"):
        parser.add_argument(arg, type=Path)
    run(**vars(parser.parse_args()))
