#!/usr/bin/env python3
"""1.5 Step 9, before any training: the baselines the learned shoulder has to beat, on the held-out shots.

    python tools/step9_baselines.py G:\\datasets\\corpora\\rudra_1_5_mix2\\fxtd_camera\\sdr_hdr_manifest.jsonl \\
        G:\\datasets\\corpora\\rudra_1_5_mix2\\moves\\video_manifest_split.jsonl --splits val,test \\
        --report reports/step9_baselines_1_5.md

For each held-out shot (val / test rows; --frames-per-shot of them) the SDR's 8-bit codes are decoded the way the
analytic route reads a BT.1886 source (display light = code^2.4: the default, whatever made the SDR) and lifted by:

  plain    no shoulder (BT.1886 alone)
  fixed    the fixed BT.1886 shoulder (1.3.1): + 2 stops * t^3 above code 165 (the Step 5 proposal for the default;
           Step 5's per-shot rule did not beat it and was dropped, so this is also "the rule-based shoulder")
  oracle   each shot's own best knee and stops on a grid, chosen against its truth: the most a one-answer-per-shot
           shoulder (what Step 9 trains) could win; not a method

Luminance only (the shoulder is achromatic). Each shot gets one exposure scale, fitted on its mid-tones (max code 40
to 110, below every knee), so the comparison is the shoulder's shape, not the exposure the SDR was rendered at.
Scored as in the plan's gate: PU21-PSNR (rudra/delivery/bench.py's encoding) of the luminance at -3 EV and +3 EV,
and the log2 error in stops above code 140 (where the shoulder acts). Per shot, then averaged over shots. numpy +
OpenCV only (no torch), so it runs anywhere.
"""
from __future__ import annotations

import argparse
import json
import sys
from collections import defaultdict
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from pipeline.hdr_io import HDRStorage, decode_hdr_u16  # noqa: E402

FIXED = (165.0, 2.0)
KNEES = np.arange(110.0, 236.0, 5.0)
STOPS = np.arange(0.0, 6.01, 0.25)
MID = (40, 110)
SEL = 140
EVS = (-3.0, 3.0)
W709 = np.array([0.2126, 0.7152, 0.0722], np.float32)
W2020 = np.array([0.2627, 0.6780, 0.0593], np.float32)
WIDTH = 480

# PU21 (banding + glare), as rudra/delivery/bench.py; copied so this tool needs no torch import chain.
_PU21 = (0.353487901, 0.3734658629, 8.277049286e-05, 0.9062562627, 0.09150303166, 0.9099517204, 596.3148142)
_PU21_MIN, _PU21_MAX = 0.005, 10000.0


def pu21(y):
    p0, p1, p2, p3, p4, p5, p6 = _PU21
    yp = np.power(np.clip(y, _PU21_MIN, _PU21_MAX), p3)
    return p6 * (np.power((p0 + p1 * yp) / (1.0 + p2 * yp), p4) - p5)


def pu_psnr(test, ref) -> float:
    mse = float(np.mean((pu21(test) - pu21(ref)) ** 2))
    peak = float(pu21(np.array(_PU21_MAX)))
    return float("inf") if mse <= 0 else 10.0 * np.log10(peak * peak / mse)


def shoulder(m, knee, stops):
    t = np.clip((m - knee / 255.0) / (1.0 - knee / 255.0), 0.0, 1.0)
    return stops * t ** 3


def remap(p: str, maps) -> str:
    for a, b in maps:
        if p.lower().startswith(a.lower()):
            return (b + p[len(a):]).replace("\\", "/")
    return p


def load_rows(paths, splits):
    out = []
    for p in paths:
        root = Path(p).parent
        for line in Path(p).read_text(encoding="utf-8").splitlines():
            if not line.strip():
                continue
            r = json.loads(line)
            if r.get("split", "train") not in splits:
                continue
            if "sdr_frames" in r:   # a video manifest: one row per frame
                for sdr, hdr in zip(r["sdr_frames"], r["hdr_frames"]):
                    out.append({"scene": r["clip_id"].rsplit(":", 2)[0] + ":" + r["clip_id"].rsplit(":", 1)[-1],
                                "split": r["split"], "sdr": sdr, "hdr": hdr, "root": root})
            else:
                out.append({"scene": r["scene_id"], "split": r["split"], "sdr": r["sdr_path"], "hdr": r["hdr_path"],
                            "root": root})
    return out


def storage_for(root: Path) -> HDRStorage:
    for d in (root, root.parent):
        cfg = d / "_ingest_config.json"
        if cfg.is_file():
            return HDRStorage.from_dict(json.loads(cfg.read_text(encoding="utf-8"))["storage"])
    raise SystemExit(f"no _ingest_config.json beside {root}")


def frame(row, maps):
    sdr = cv2.imread(remap(row["sdr"], maps), cv2.IMREAD_COLOR)
    hdr = cv2.imread(remap(row["hdr"], maps), cv2.IMREAD_UNCHANGED)
    if sdr is None or hdr is None:
        return None
    h, w = sdr.shape[:2]
    size = (WIDTH, max(1, round(h * WIDTH / w)))
    codes = cv2.resize(sdr[..., ::-1].astype(np.float32) / 255.0, size, interpolation=cv2.INTER_AREA)
    lin = decode_hdr_u16(hdr[..., ::-1], storage_for(row["root"])).astype(np.float32)
    lin = cv2.resize(lin, size, interpolation=cv2.INTER_AREA)
    root = str(row["root"]).lower()
    # FXTD and Netflix HDR are stored in BT.2020, as tools/train_shoulder_1_5.py reads them (PR #109 review).
    wt = W2020 if ("fxtd" in root or "netflix" in root) else W709
    ytrue = (lin @ wt) * 203.0                          # nits
    y = (np.power(codes, 2.4) @ W709) * 100.0          # BT.1886 display light, nits on a 100-nit display
    m = codes.max(axis=-1)
    return m, y, ytrue


def score(pred, true, m) -> dict:
    sel = m >= SEL / 255.0
    lg = np.abs(np.log2(np.maximum(pred[sel], 1e-4)) - np.log2(np.maximum(true[sel], 1e-4))) if sel.any() else np.array([])
    return {**{f"pu_{ev:+.0f}ev": pu_psnr(pred * 2 ** ev, true * 2 ** ev) for ev in EVS},
            "stops_above_140": float(lg.mean()) if lg.size else float("nan")}


def run(rows, maps, frames_per_shot: int) -> dict:
    by_shot = defaultdict(list)
    for r in rows:
        by_shot[(r["split"], r["scene"])].append(r)
    per = {"plain": defaultdict(list), "fixed": defaultdict(list), "oracle": defaultdict(list)}
    oracle_params = []
    n_shots = defaultdict(int)
    for (split, scene), rs in sorted(by_shot.items()):
        rs = sorted(rs, key=lambda r: r["sdr"])
        k = min(frames_per_shot, len(rs))
        picks = [rs[round(i * (len(rs) - 1) / max(k - 1, 1))] for i in range(k)]
        fr = [f for f in (frame(r, maps) for r in picks) if f is not None]
        if not fr:
            continue
        m = np.concatenate([f[0].ravel() for f in fr])
        y = np.concatenate([f[1].ravel() for f in fr])
        yt = np.concatenate([f[2].ravel() for f in fr])
        mid = (m >= MID[0] / 255.0) & (m <= MID[1] / 255.0) & (y > 0) & (yt > 0)
        if mid.sum() < 50:
            continue
        s = float(np.median(np.log2(yt[mid])) - np.median(np.log2(y[mid])))
        base = y * 2 ** s
        res = {"plain": base, "fixed": base * 2 ** shoulder(m, *FIXED)}
        best, best_p = None, FIXED
        sel = m >= SEL / 255.0
        # The oracle is the grid point with the lowest mean absolute log error above the knee, a log-error
        # oracle: close to, but not by construction, the PU21 ceiling (PR #109 review).
        if sel.any():   # the grid on the pixels it changes only
            ms, lb, lt = m[sel], np.log2(np.maximum(base[sel], 1e-4)), np.log2(np.maximum(yt[sel], 1e-4))
            for knee in KNEES:
                for st in STOPS:
                    e = float(np.mean(np.abs(lb + shoulder(ms, knee, st) - lt)))
                    if best is None or e < best:
                        best, best_p = e, (float(knee), float(st))
        res["oracle"] = base * 2 ** shoulder(m, *best_p)
        oracle_params.append(best_p)
        for name, pred in res.items():
            sc = score(pred, yt, m)
            for kk, v in sc.items():
                per[name][(split, kk)].append(v)
        n_shots[split] += 1
    summary = {name: {f"{sp}/{kk}": float(np.nanmean(v)) for (sp, kk), v in d.items()} for name, d in per.items()}
    knees = [p[0] for p in oracle_params]
    stops = [p[1] for p in oracle_params]
    return {"shots": dict(n_shots), "methods": summary,
            "oracle_knee_median": float(np.median(knees)) if knees else None,
            "oracle_stops_median": float(np.median(stops)) if stops else None}


def render(res: dict, sources) -> str:
    L = ["# Step 9 baselines (1.5)", "", "Held-out shots: " + ", ".join(f"{k} {v}" for k, v in res["shots"].items()),
         "Sources: " + ", ".join(Path(s).parent.name + "/" + Path(s).name for s in sources), "",
         "| method | split | PU21-PSNR -3 EV (dB) | PU21-PSNR +3 EV (dB) | error above code 140 (stops) |", "|---|---|---|---|---|"]
    for name in ("plain", "fixed", "oracle"):
        d = res["methods"][name]
        for sp in sorted({k.split("/")[0] for k in d}):
            L.append(f"| {name} | {sp} | {d.get(f'{sp}/pu_-3ev', float('nan')):.2f} | {d.get(f'{sp}/pu_+3ev', float('nan')):.2f} "
                     f"| {d.get(f'{sp}/stops_above_140', float('nan')):.3f} |")
    L += ["", f"Oracle (each shot's best knee / stops on the grid): median knee {res['oracle_knee_median']}, "
          f"median stops {res['oracle_stops_median']}. The oracle is each shot's best grid point by log error: close to, not by construction, the PU21 ceiling; "
          "Step 9's gate asks the learned one to beat `fixed` on the test split at -3 and +3 EV."]
    return "\n".join(L) + "\n"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("manifests", nargs="+")
    ap.add_argument("--splits", default="val,test")
    ap.add_argument("--frames-per-shot", type=int, default=3)
    ap.add_argument("--path-map", action="append", default=[])
    ap.add_argument("--report", default=None)
    ap.add_argument("--json", default=None)
    a = ap.parse_args(argv)
    maps = [tuple(m.split("=", 1)) for m in a.path_map]
    rows = load_rows(a.manifests, set(a.splits.split(",")))
    res = run(rows, maps, a.frames_per_shot)
    text = render(res, a.manifests)
    print(text)
    if a.report:
        Path(a.report).write_text(text, encoding="utf-8")
    if a.json:
        Path(a.json).write_text(json.dumps(res, indent=1), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
