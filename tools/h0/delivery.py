"""G03 static and modulated dev charts. All data stays in memory, no video files needed."""
import argparse
import hashlib
import json
import subprocess
from pathlib import Path

import numpy as np

from tools.b0.run import pq_to_nits
from tools.h0.metrics import W
from tools.step15_clean import tpdf

ROOT = Path(__file__).resolve().parents[2]
FF = ROOT / "build/native_gate_b/app/Release/ffmpeg/ffmpeg.exe"
REG = ROOT / "configs/experiments/g03_controls_1_5.json"
N, H, WIDTH = 48, 180, 320


def ff(args, data):
    return subprocess.run([str(FF), "-nostdin", "-loglevel", "error", *args], input=data, check=True,
                          stdout=subprocess.PIPE, timeout=60).stdout


def raw(fmt):
    return ["-f", "rawvideo", "-pix_fmt", fmt, "-video_size", f"{WIDTH}x{H}", "-framerate", "24", "-i", "-"]


def pq(nits):
    y = (nits/10000.) ** (2610/16384)
    return ((3424/4096 + 2413/128*y)/(1+2392/128*y))**(2523/32)


def chart(modulated):
    x = np.geomspace(.05, 10, WIDTH)
    tint = np.repeat(np.array([[1., 1., 1.], [1.3, .85, .5], [.6, 1., 1.6]]), H//3, axis=0)
    light = x[None, :, None] * (tint / (tint @ W)[:, None])[:, None, :]
    stops = .005 * (1 - 2 * (np.arange(N) % 2)) if modulated else np.zeros(N)
    return pq(light[None] * (2.**stops)[:, None, None, None]).astype(np.float32)


def rgb16(code):
    return np.rint(np.clip(code, 0, 1)*65535).astype("<u2")


def to_yuv(rgb, fmt):
    vf = ("format=gbrp16le,zscale=matrixin=gbr:transferin=smpte2084:primariesin=2020:rangein=full:"
          f"matrix=2020_ncl:transfer=smpte2084:primaries=2020:range=limited,format={fmt}")
    yuv = ff(raw("rgb48le") + ["-vf", vf, "-pix_fmt", fmt, "-f", "rawvideo", "-"], rgb.tobytes())
    if len(yuv) != N*H*WIDTH*(6 if fmt == "yuv444p10le" else 3):
        raise ValueError("Raw 10-bit stream does not match the registered dimensions")
    return yuv


def decode_yuv(data, fmt):
    vf = ("zscale=matrixin=2020_ncl:transferin=smpte2084:primariesin=2020:rangein=limited:"
          "matrix=gbr:transfer=smpte2084:primaries=2020:range=full,format=gbrp16le,format=rgb48le")
    rgb = ff(raw(fmt) + ["-vf", vf, "-pix_fmt", "rgb48le", "-f", "rawvideo", "-"], data)
    return np.frombuffer(rgb, "<u2").reshape(N, H, WIDTH, 3) / 65535.


def hevc(yuv):
    params = "pools=2:frame-threads=1:log-level=error:hdr-opt=1:repeat-headers=1:colorprim=bt2020:transfer=smpte2084:colormatrix=bt2020nc"
    enc = ff(raw("yuv420p10le") + ["-c:v", "libx265", "-preset", "medium", "-crf", "12",
                                   "-x265-params", params, "-f", "hevc", "-"], yuv)
    dec = ff(["-f", "hevc", "-i", "-", "-pix_fmt", "yuv420p10le", "-f", "rawvideo", "-"], enc)
    if len(dec) != len(yuv):
        raise ValueError("HEVC changed frame count")
    return dec


def signals(code, dither):
    if dither:
        code = code.copy()
        for i in range(N):
            code[i] = np.clip(code[i] + tpdf((H, WIDTH), i)[..., None] / 876., 0, 1)
    packed = rgb16(code)
    q = packed / 65535.
    yield "rgb16", q
    yield "full10", np.rint(q * 1023) / 1023
    yield "limited10", np.rint(q * 876) / 876
    for fmt in ("yuv444p10le", "yuv420p10le"):
        yuv = to_yuv(packed, fmt)
        yield fmt, decode_yuv(yuv, fmt)
        if fmt == "yuv420p10le":
            yield "hevc", decode_yuv(hevc(yuv), fmt)


def log_y(code):
    return np.log2(np.maximum(1e-6, pq_to_nits(code) @ W))


def measure(modulated):
    code = chart(modulated)
    ref = log_y(rgb16(code)/65535.)
    truth = np.diff(ref, axis=0)
    x = np.geomspace(.05, 10, WIDTH)
    rows = {}
    checks = {"expected_movement": bool(truth.any()) == modulated}
    for dither in (False, True):
        for name, encoded in signals(code, dither):
            arm = ("dither_" if dither else "plain_") + name
            dy = np.diff(log_y(encoded), axis=0)
            if not modulated and not dither and name != "hevc":
                checks[arm] = not bool(dy.any())
            if arm == "plain_rgb16":
                checks["identity"] = bool(np.array_equal(dy, truth))
            rows[arm] = {}
            for band, mask in (("0.05_to_0.1", x < .1), ("0.1_to_1", (.1 <= x) & (x < 1)), ("1_to_10", x >= 1)):
                rows[arm][band] = {"p95": float(np.quantile(np.abs(dy[:, :, mask]), .95)),
                                   "error_p95": float(np.quantile(np.abs((dy-truth)[:, :, mask]), .95))}
    return {"checks": checks, "arms": rows}


def main():
    p = argparse.ArgumentParser()
    p.add_argument("out", type=Path)
    args = p.parse_args()
    reg = json.loads(REG.read_text())
    if hashlib.sha256(FF.read_bytes()).hexdigest() != reg["ffmpeg_sha256"]:
        raise ValueError("Wrong FFmpeg build")
    if tpdf((5, 9), 3)[2, 7] != -0.009212997276335955:
        raise ValueError("Dither mismatch")
    data = {"static": measure(False), "modulated": measure(True)}
    passed = all(all(v["checks"].values()) for v in data.values())
    data.update(registration=hashlib.sha256(REG.read_bytes()).hexdigest(), verdict="PASS" if passed else "FAIL")
    with args.out.open("x") as f:
        json.dump(data, f, indent=2, allow_nan=False)
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
