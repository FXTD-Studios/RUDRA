"""Step 25 (1.5): find which step of evaluate.py's clean-and-measure path changes the codes with this machine's ffmpeg.

The do-nothing check (diagnose_select.py) lost 1.95 dB: a zero model's cleaned copy scored worse than the encode it
was made from. The path has four steps; this checks each on one test pair:
  1 decode8(enc)            the encode as 8-bit codes (what the model sees)                       -> A
  2 metrics.frames(enc)     the encode as the gate reads it (yuv420p16le / 256)                   -> B   (B should be A)
  3 clean() with zero model the 10-bit FFV1 copy, read back raw as yuv420p10le                    -> C   (C should be 4A)
  4 metrics.frames(copy)    the copy as the gate reads it                                         -> D   (D should be A)
For each: frame counts, mean and max difference, a fit (slope, offset) and the frame shift that matches best.

  python tools/compression_model/probe_roundtrip.py --data G:/rudra_training/ccm_1_5b
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import evaluate as E  # noqa: E402
import metrics  # noqa: E402  (evaluate.py put tools/compression_eval on the path)
from model import Net  # noqa: E402


def probe(path: str) -> dict:
    p = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-count_frames", "-show_entries",
                        "stream=codec_name,pix_fmt,width,height,color_range,color_space,color_transfer,color_primaries,"
                        "r_frame_rate,avg_frame_rate,start_time,nb_read_frames", "-of", "json", path],
                       stdout=subprocess.PIPE, text=True)
    try:
        return json.loads(p.stdout)["streams"][0]
    except Exception:
        return {"error": p.stdout[-300:]}


def read16(path: str, w: int, h: int):
    metrics.W, metrics.H = w, h
    return [(y.copy(), np.concatenate([u.ravel(), v.ravel()])) for y, u, v in metrics.frames(path)]


def read10(path: str, w: int, h: int):
    a = np.frombuffer(subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-f", "rawvideo", "-pix_fmt", "yuv420p10le", "-"],
                                     stdout=subprocess.PIPE, check=True).stdout, np.uint16)
    ny, nc = w * h, (w // 2) * (h // 2)
    n = a.size // (ny + 2 * nc)
    a = a[: n * (ny + 2 * nc)].reshape(n, ny + 2 * nc).astype(np.float32)
    return [(f[:ny].reshape(h, w), f[ny:]) for f in a]


def cmp(name: str, ref, test, scale: float = 1.0) -> dict:
    """ref, test: lists of (y, uv). test is divided by scale before comparing."""
    n = min(len(ref), len(test))
    dy = np.concatenate([(test[i][0] / scale - ref[i][0]).ravel() for i in range(n)])
    duv = np.concatenate([(test[i][1] / scale - ref[i][1]).ravel() for i in range(n)])
    ry = np.concatenate([ref[i][0].ravel() for i in range(n)])
    ty = ry + dy
    slope, off = np.polyfit(ry[::97], ty[::97], 1)
    shifts = {}
    mid = n // 2
    for s in (-2, -1, 0, 1, 2):
        if 0 <= mid + s < len(test):
            shifts[s] = float(np.abs(test[mid + s][0] / scale - ref[mid][0]).mean())
    r = {"step": name, "frames_ref": len(ref), "frames_test": len(test),
         "y_mean_diff": float(dy.mean()), "y_mean_abs": float(np.abs(dy).mean()), "y_max_abs": float(np.abs(dy).max()),
         "uv_mean_diff": float(duv.mean()), "uv_mean_abs": float(np.abs(duv).mean()), "uv_max_abs": float(np.abs(duv).max()),
         "fit_slope": float(slope), "fit_offset": float(off),
         "best_shift": min(shifts, key=shifts.get), "abs_by_shift": shifts}
    r["exact"] = r["y_max_abs"] < 1e-3 and r["uv_max_abs"] < 1e-3 and len(ref) == len(test)
    return r


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", required=True)
    ap.add_argument("--pair", type=int, default=0, help="which test pair (evaluate.py's order)")
    ap.add_argument("--device", default="cuda")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.dirname(HERE)), "reports", "step25_roundtrip_probe.json"))
    a = ap.parse_args()
    p = E.test_pairs(a.data)[a.pair]
    w, h = E.size_of(p["ref"])
    ver = subprocess.run(["ffmpeg", "-version"], stdout=subprocess.PIPE, text=True).stdout.splitlines()[0]
    copy = os.path.join(a.data, "_probe_identity.mkv")
    E.clean(Net().to(a.device).eval(), p["enc"], copy, w, h, a.device)

    y8, uv8 = E.decode8(p["enc"], w, h)
    A = [(y8[i].astype(np.float32), uv8[i].reshape(-1).astype(np.float32)) for i in range(len(y8))]
    rows = [cmp("2 gate read of the encode vs decode8", A, read16(p["enc"], w, h)),
            cmp("3 the 10-bit copy read raw, /4, vs decode8", A, read10(copy, w, h), 4.0),
            cmp("4 gate read of the copy vs decode8", A, read16(copy, w, h))]
    info = {"ffmpeg": ver, "pair": p["id"], "size": f"{w}x{h}", "probe_enc": probe(p["enc"]), "probe_copy": probe(copy),
            "probe_ref": probe(p["ref"]), "steps": rows}
    os.remove(copy)
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    json.dump(info, open(a.out, "w"), indent=1)
    print(ver, "|", p["id"], w, "x", h)
    for k in ("probe_ref", "probe_enc", "probe_copy"):
        s = info[k]
        print(f"{k[6:]:5s}", {x: s.get(x) for x in ("codec_name", "pix_fmt", "color_range", "color_space", "r_frame_rate",
                                                   "start_time", "nb_read_frames")})
    for r in rows:
        print(f"\n{r['step']}: {'EXACT' if r['exact'] else 'DIFFERS'}  frames {r['frames_ref']} vs {r['frames_test']}")
        print(f"  Y  mean {r['y_mean_diff']:+.4f}  mean|d| {r['y_mean_abs']:.4f}  max|d| {r['y_max_abs']:.3f}  "
              f"fit test = {r['fit_slope']:.5f} x ref {r['fit_offset']:+.4f}")
        print(f"  UV mean {r['uv_mean_diff']:+.4f}  mean|d| {r['uv_mean_abs']:.4f}  max|d| {r['uv_max_abs']:.3f}")
        print(f"  frame shift: best {r['best_shift']:+d}  " + "  ".join(f"{k:+d}:{v:.3f}" for k, v in r["abs_by_shift"].items()))
    print("\nwritten:", a.out)
    ok = all(r["exact"] for r in rows)
    print("ALL EXACT" if ok else "NOT EXACT: the scoring path changes the codes")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
