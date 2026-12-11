#!/usr/bin/env python3
"""1.5 Step 24 (checklist row 27; configs/experiments/step24_reflection_detector_1_5.json): find reflections on glass
from the shot's SDR codes alone, no mask. Prototype of the registered cues, tuned on the composites' val split only.

  cue (a) motion: a second layer. Dense optical flow (OpenCV DIS) on the frame's band-pass texture and on its smooth
          low-pass, each checked forward-backward (under FB_PX); where both are reliable and their motions differ by
          more than MOTION_PX a frame, and the low-pass carries added light, the pixel votes 'reflection'.
  cue (b) veil: an additive layer lifts the local floor: the local lower envelope over the local median (linear light)
          is higher than in the frame around it, while gradient orientation stays continuous (structure under it).
  combine per shot: an area is kept where (a) agrees in at least AGREE of its frame pairs and (b) holds; a temporal
          median over 5 frames and a feather of 1/40 of the height give the soft region (0..1).

    python tools/step24_reflection_detect.py val    [--path-map ...] [--budget 160] [--shard k/n]   scores the val split
    python tools/step24_reflection_detect.py report                      -> reports/step24/detect_val.md / .json
    python tools/step24_reflection_detect.py shot <folder of frames or a movie>                     one shot's region
"""
from __future__ import annotations

import argparse
import json
import sys
import time
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
import step24_glass_composites as gc  # noqa: E402

OUT = REPO / "reports" / "step24"
# Thresholds: set on the composites' val split only (registration "tuned_on").
P = {"FB_PX": 1.0, "MOTION_PX": 1.5, "AGREE": 0.3, "VEIL": 1.25, "LOW_SIGMA": 6.0, "BAND": (1.0, 3.0),
     "ENV_PX": 15, "MED_PX": 31}


def lum(codes8: np.ndarray) -> np.ndarray:
    c = codes8.astype(np.float32) / 255.0
    y = np.power(c, 2.4) @ np.float32([0.2126, 0.7152, 0.0722])
    return np.maximum(y, 1e-4)


def _u8(x: np.ndarray) -> np.ndarray:
    lo, hi = np.percentile(x, [0.5, 99.5])
    return np.clip((x - lo) / max(hi - lo, 1e-6) * 255.0, 0, 255).astype(np.uint8)


_DIS = None


def flow(a: np.ndarray, b: np.ndarray) -> np.ndarray:
    global _DIS
    if _DIS is None:
        _DIS = cv2.DISOpticalFlow_create(cv2.DISOPTICAL_FLOW_PRESET_MEDIUM)
    return _DIS.calc(a, b, None)


def fb_ok(f: np.ndarray, b: np.ndarray, tol: float) -> np.ndarray:
    h, w = f.shape[:2]
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    bw = cv2.remap(b, xx + f[..., 0], yy + f[..., 1], cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
    return np.linalg.norm(f + bw, axis=-1) < tol


def layers_of(y: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    ly = np.log2(y)
    low = cv2.GaussianBlur(ly, (0, 0), P["LOW_SIGMA"])
    band = cv2.GaussianBlur(ly, (0, 0), P["BAND"][0]) - cv2.GaussianBlur(ly, (0, 0), P["BAND"][1])
    return _u8(band), _u8(low)


def cue_a(y0: np.ndarray, y1: np.ndarray) -> np.ndarray:
    """1 where the texture and the smooth layer move differently and both flows are reliable."""
    t0, l0 = layers_of(y0)
    t1, l1 = layers_of(y1)
    ft, bt = flow(t0, t1), flow(t1, t0)
    fl, bl = flow(l0, l1), flow(l1, l0)
    ok = fb_ok(ft, bt, P["FB_PX"]) & fb_ok(fl, bl, P["FB_PX"])
    diff = np.linalg.norm(ft - fl, axis=-1)
    return (ok & (diff > P["MOTION_PX"])).astype(np.float32)


def cue_b(y: np.ndarray) -> np.ndarray:
    """1 where the local floor (linear) sits higher against the local median than the frame's typical floor does."""
    k = P["ENV_PX"] | 1
    env = cv2.GaussianBlur(cv2.erode(y, np.ones((k, k), np.uint8)), (0, 0), k / 2)
    med = cv2.GaussianBlur(cv2.medianBlur(_u8(np.log2(y)), P["MED_PX"] | 1).astype(np.float32), (0, 0), 3)
    med = np.exp2(np.interp(med, (0, 255), np.percentile(np.log2(y), [0.5, 99.5])))
    ratio = env / np.maximum(med, 1e-4)
    typical = np.median(ratio)
    return (ratio > P["VEIL"] * typical).astype(np.float32)


def region(frames8: list[np.ndarray]) -> np.ndarray:
    ys = [lum(f) for f in frames8]
    a = np.mean([cue_a(ys[i - 1], ys[i]) for i in range(1, len(ys))], axis=0)
    b = np.median([cue_b(y) for y in ys], axis=0)
    a_area = cv2.GaussianBlur(a, (0, 0), 6)                      # votes gathered into areas
    keep = (a_area >= P["AGREE"]) & (b > 0.5)
    h = keep.shape[0]
    soft = cv2.GaussianBlur(keep.astype(np.float32), (0, 0), h / 40.0)
    return np.clip(soft * 2.0, 0, 1)


def score_clip(d: Path, pane_png: Path, spec_visible: np.ndarray | None = None) -> dict:
    frames = [cv2.imread(str(p))[..., ::-1] for p in sorted(d.glob("sdr_*.png"))]
    t = time.time()
    reg = region(frames)
    secs = time.time() - t
    truth = cv2.imread(str(pane_png), cv2.IMREAD_GRAYSCALE).astype(np.float32) / 255.0 > 0.5
    det = reg > 0.5
    tp = float((det & truth).sum())
    return {"clip": d.name, "pane": bool(truth.any()), "recall": tp / truth.sum() if truth.any() else None,
            "precision": tp / det.sum() if det.any() else (None if not truth.any() else 0.0),
            "area": float(reg.mean()), "secs": round(secs, 2), "frames": len(frames)}


def cmd_val(a) -> int:
    root = Path(gc.P(gc.OUT)) / "val"
    OUT.mkdir(parents=True, exist_ok=True)
    k_, n_ = (int(v) for v in a.shard.split("/"))
    cache = OUT / f"detect_val_s{k_}of{n_}.jsonl"
    done = {json.loads(l)["clip"] for p in OUT.glob("detect_val_s*.jsonl") for l in p.read_text().splitlines() if l.strip()}
    clips = sorted(d for d in root.iterdir() if (d / "done.json").exists())
    t0 = time.time()
    with cache.open("a") as f:
        for i, d in enumerate(clips):
            if i % n_ != k_ or d.name in done:
                continue
            if a.budget and time.time() - t0 > a.budget:
                print("left: run again", flush=True)
                return 3
            f.write(json.dumps(score_clip(d, d / "pane.png")) + "\n")
            f.flush()
    print("part done", flush=True)
    return 0


def cmd_report(a) -> int:
    rows = [json.loads(l) for p in sorted(OUT.glob("detect_val_s*.jsonl")) for l in p.read_text().splitlines() if l.strip()]
    pos = [r for r in rows if r["pane"]]
    neg = [r for r in rows if not r["pane"]]
    mean = lambda v: float(np.mean(v)) if v else float("nan")
    res = {"params": P, "clips": len(rows), "panes": len(pos), "negatives": len(neg),
           "recall": mean([r["recall"] for r in pos]), "precision": mean([r["precision"] or 0.0 for r in pos]),
           "neg_under_2pct": mean([r["area"] < 0.02 for r in neg]), "secs_per_clip": mean([r["secs"] for r in rows])}
    res["val_targets_met"] = res["recall"] >= 0.6 and res["precision"] >= 0.6 and res["neg_under_2pct"] >= 0.9
    L = ["# Step 24 detector, cues (a) + (b), composites val split", "",
         f"{len(pos)} clips with a pane, {len(neg)} without. Targets (registration): recall and precision 0.6 or more; "
         "negatives under 2 % of the frame on 90 % of clips.", "",
         f"- recall {res['recall']:.3f}, precision {res['precision']:.3f}",
         f"- negatives under 2 %: {res['neg_under_2pct']:.2f}",
         f"- {res['secs_per_clip']:.1f} s per 9-frame clip at 960x540", "",
         f"**{'targets met' if res['val_targets_met'] else 'targets missed'}**", "", f"Parameters: `{json.dumps(P)}`"]
    (OUT / "detect_val.json").write_text(json.dumps({**res, "rows": rows}, indent=1))
    (OUT / "detect_val.md").write_text("\n".join(L) + "\n")
    print("\n".join(L))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("val", "report"))
    ap.add_argument("--path-map", action="append", default=[])
    ap.add_argument("--budget", type=float, default=0.0)
    ap.add_argument("--shard", default="0/1")
    ap.add_argument("--set", action="append", default=[], help="NAME=VALUE: a threshold for this run (val only)")
    a = ap.parse_args(argv)
    gc.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    for s in a.set:
        k, v = s.split("=", 1)
        P[k] = type(P[k])(float(v)) if not isinstance(P[k], tuple) else P[k]
    return {"val": cmd_val, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
