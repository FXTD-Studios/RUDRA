"""Registered G03 delivery diagnostic. Use an empty output folder and the dev smoothing directory."""
import argparse
import json
from pathlib import Path
import subprocess
from unittest.mock import patch

import numpy as np

from tools.h0 import delivery as d


def probe(movie, fmt, colour_range):
    stream = json.loads(subprocess.check_output([
        "ffprobe", "-v", "error", "-select_streams", "v:0", "-show_streams", "-of", "json", str(movie)
    ]))["streams"][0]
    expected = dict(width=1280, height=720, pix_fmt=fmt, color_range=colour_range,
                    color_transfer="smpte2084", color_primaries="bt2020", avg_frame_rate="24/1")
    if fmt == "yuv420p10le":
        expected["color_space"] = "bt2020nc"
    for k, v in expected.items():
        if stream.get(k) != v:
            raise ValueError((movie, k, stream.get(k), v))
    return d.ff(["-i", str(movie), "-map", "0:v:0", "-fps_mode", "passthrough", "-pix_fmt",
                 "rgb48le" if fmt == "gbrp16le" else fmt, "-f", "rawvideo", "-"], b"")


def compare(ref, y):
    def delta(a):
        return np.diff(np.log2(np.maximum(a, .005)), axis=0)
    base, test = delta(ref), delta(y)
    eligible = (ref >= .05) & (ref <= 10)
    mask = eligible[:-1] & eligible[1:]
    still = mask & (np.abs(base) <= .01)
    moving = mask & (np.abs(base) > .10)
    n = int(still.sum())
    p95 = float(np.percentile(np.abs(test[still]), 95)) if n >= 1000 else None
    return dict(still=n, p95=p95, result="NOT_MEASURED" if p95 is None else "PASS" if p95 <= .10 else "FAIL",
                changing=int(moving.sum()), suppressed=int((np.abs(test[moving]) <= .10).sum()),
                residual_p95=float(np.percentile(np.abs(test[moving]-base[moving]), 95)) if moving.any() else None)


def run(cli, folder, out):
    out.mkdir()
    lut = d.pq_to_nits(np.arange(65536)/65535.)
    with patch.multiple(d, N=9, H=720, WIDTH=1280), (out/"scores.jsonl").open("x") as log:
        for name in ("artist_workshop", "modern_buildings_night"):
            src = folder / f"tif_{name}_4k_0-8_1.shipped.mkv"
            raw = probe(src, "gbrp16le", "pc")
            codes = np.frombuffer(raw, "<u2").reshape(9, 720, 1280, 3)
            frames = out / name
            frames.mkdir()
            ref = np.empty(codes.shape[:-1])
            for i, frame in enumerate(codes):
                linear = lut[frame]
                ref[i] = linear @ d.W
                np.save(frames/f"{i:03d}.npy", linear.astype(np.float32))

            def record(stage, y):
                if not np.isfinite(y).all():
                    raise ValueError(stage)
                result = dict(clip=name, stage=stage, **compare(ref, y))
                log.write(json.dumps(result)+"\n")
                log.flush()
                print(result, flush=True)

            for stage, signal in d.signals(codes/65535., False):
                if stage == "full10":
                    continue
                if stage == "rgb16" and not np.array_equal(codes, d.rgb16(signal)):
                    raise ValueError("Lossless mismatch")
                record(stage, np.stack([d.pq_to_nits(f) @ d.W for f in signal]))
            result = json.loads(subprocess.check_output([
                str(cli), "deliver", str(frames), "--target", "hdr10", "--output", str(out/(name+"_native")),
                "--strict-colour", "--source-space", "rec2020", "--nits-scale", "1", "--fps", "24",
                "--peak-nits", "1000"], timeout=180))
            data = probe(Path(result["file"]), "yuv420p10le", "tv")
            decoded = d.decode_yuv(data, "yuv420p10le")
            record("native", lut[d.rgb16(decoded)] @ d.W)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for arg in ("cli", "folder", "out"):
        parser.add_argument(arg, type=Path)
    run(**vars(parser.parse_args()))
