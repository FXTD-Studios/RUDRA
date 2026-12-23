#!/usr/bin/env python3
"""1.5 Step 13 study: lamps glow, white surfaces stay (configs/experiments/step13_light_surface_1_5.json).

Development data only (the training pairs' train and val splits; never Meridian or the moves test). For each pair, at
960 wide as Step 10 scored: the SDR codes, the HDR truth in BT.2020 nits, the 1.5 shoulder's prediction
(step10_baselines.analytic) after the mid-tone exposure fit, and the near-white area (max code >= 230). Each connected
near-white area becomes one row: what the SDR alone says about it (size, share clipped, contrast with its surround, the
falloff around it, saturation, shape) and what the truth says (its level against the shoulder's, in stops).

    python tools/step13_study.py collect [--per-source 120] [--budget 2.5] [--path-map G:\\=/mnt/g/]
    python tools/step13_study.py analyse

collect is resumable (reports/step13/regions.jsonl, one line per area; frames.jsonl, one per pair).
"""
from __future__ import annotations

import argparse
import json
import sys
import time
import zlib
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))
import step10_baselines as s10  # noqa: E402
import step9_baselines as b9  # noqa: E402

CORPUS = "G:\\datasets\\corpora\\rudra_1_5_mix2"
OUT = REPO / "reports" / "step13"
WIDTH = 960
NEAR_WHITE = 230
CLIPPED = 250
# where each source's pairs are listed, and the primaries of its HDR (Step 9 / Step 10: FXTD and Netflix BT.2020)
SOURCES = {
    "polyhaven": ("polyhaven_stills_manifest.jsonl", "709"),
    "nocturne": ("netflix_open_manifest.jsonl", "2020"),
    "fxtd": ("fxtd_camera/sdr_hdr_manifest.jsonl", "2020"),
    "moves": ("moves/video_manifest_split.jsonl", "709"),
}
MAPS: list = []


def path(p: str) -> str:
    return b9.remap(p, MAPS)


def rows_of(source: str) -> list[dict]:
    man, prim = SOURCES[source]
    rows = [json.loads(l) for l in Path(path(CORPUS + "\\" + man.replace("/", "\\"))).read_text(encoding="utf-8").splitlines() if l.strip()]
    out = []
    for r in rows:
        if r.get("split") not in ("train", "val") or r.get("excluded"):
            continue
        if source == "nocturne" and "meridian" in (r.get("title") or r.get("asset_id", "")).lower():
            continue                                                   # Meridian is the held-out test
        if source == "moves":                                          # the clip's middle frame
            mid = len(r["sdr_frames"]) // 2
            r = {"asset_id": r["clip_id"], "sdr_path": r["sdr_frames"][mid], "hdr_path": r["hdr_frames"][mid],
                 "split": r["split"], "sdr_curve": "mix:v2", "scene_id": r["scene_id"]}
        out.append({**r, "source": source, "primaries": prim})
    # a fixed, spread sample: ordered by a hash of the id, not by the file's order (scenes come in runs)
    out.sort(key=lambda r: zlib.crc32(str(r["asset_id"]).encode()))
    return out


def read_pair(r):
    sdr = cv2.imread(path(r["sdr_path"]), cv2.IMREAD_COLOR)
    hdr = cv2.imread(path(r["hdr_path"]), cv2.IMREAD_UNCHANGED)
    if sdr is None or hdr is None:
        return None
    h, w = sdr.shape[:2]
    size = (WIDTH, max(1, round(h * WIDTH / w)))
    codes = cv2.resize(sdr[..., ::-1].astype(np.float32) / 255.0, size, interpolation=cv2.INTER_AREA)
    root = Path(path(r["hdr_path"])).parent.parent
    lin = b9.decode_hdr_u16(hdr[..., ::-1], b9.storage_for(root)).astype(np.float32)
    lin = cv2.resize(lin, size, interpolation=cv2.INTER_AREA)
    if r["primaries"] == "709":
        lin = lin @ s10.M709_2020.T
    return codes, np.maximum(lin, 0.0) * 203.0


def luma_codes(codes):
    """The SDR's own display light (BT.1886, 2.4), Rec.709 weights: what the SDR alone shows."""
    return np.power(codes, 2.4) @ b9.W709


def area_rows(codes, ty, sy, k):
    m8 = np.rint(codes * 255.0).max(-1)
    nw = (m8 >= NEAR_WHITE).astype(np.uint8)
    n, lab, stats, _ = cv2.connectedComponentsWithStats(nw, connectivity=8)
    H, W = nw.shape
    disp = luma_codes(codes)
    d = np.log2(np.maximum(ty, 1e-4)) - np.log2(np.maximum(k * sy, 1e-4))        # truth over the shoulder, stops
    mx, mn = codes.max(-1), codes.min(-1)
    sat = np.where(mx > 1e-4, (mx - mn) / np.maximum(mx, 1e-4), 0.0)
    out = []
    k3 = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (3, 3))
    k13 = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (13, 13))
    k33 = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (33, 33))
    for i in range(1, n):
        x, y, w, h, area = stats[i]
        if area < 4:
            continue
        x0, y0, x1, y1 = max(0, x - 20), max(0, y - 20), min(W, x + w + 20), min(H, y + h + 20)
        reg = (lab[y0:y1, x0:x1] == i).astype(np.uint8)
        r1 = cv2.dilate(reg, k13) & ~cv2.dilate(reg, k3) & 1             # 1-6 px around it
        r2 = cv2.dilate(reg, k33) & ~cv2.dilate(reg, k13) & 1            # 6-16 px around it
        sel = reg.astype(bool)
        D = disp[y0:y1, x0:x1]
        dv = d[y0:y1, x0:x1][sel]
        tv = ty[y0:y1, x0:x1][sel]
        reg_l = float(np.median(D[sel]))
        l1 = float(np.median(D[r1.astype(bool)])) if r1.any() else reg_l
        l2 = float(np.median(D[r2.astype(bool)])) if r2.any() else l1
        out.append({
            "area_px": int(area), "area_frac": float(area / (H * W)), "bbox_fill": float(area / max(1, w * h)),
            "aspect": float(max(w, h) / max(1, min(w, h))), "touches_border": bool(x == 0 or y == 0 or x + w == W or y + h == H),
            "clipped_share": float((m8[y0:y1, x0:x1][sel] >= CLIPPED).mean()),
            "mean_code": float(m8[y0:y1, x0:x1][sel].mean()), "sat": float(sat[y0:y1, x0:x1][sel].mean()),
            "contrast_stops": float(np.log2(max(reg_l, 1e-5) / max(l1, 1e-5))),
            "falloff_stops": float(np.log2(max(l1, 1e-5) / max(l2, 1e-5))),
            "truth_over_shoulder_stops": float(np.median(dv)), "truth_over_shoulder_p90": float(np.percentile(dv, 90)),
            "truth_nits_median": float(np.median(tv)), "white_nits": float(k * 203.0),
            "light_share": float((dv >= 1.0).mean()), "surface_share": float((dv <= 0.0).mean()),
        })
    return out


def cmd_collect(a):
    OUT.mkdir(parents=True, exist_ok=True)
    fpath, rpath = OUT / "frames.jsonl", OUT / "regions.jsonl"
    done = {json.loads(l)["asset_id"] for l in fpath.read_text().splitlines() if l.strip()} if fpath.exists() else set()
    t0 = time.time()
    todo = []
    for src in SOURCES:
        rows = rows_of(src)
        for split, share in (("train", 0.75), ("val", 0.25)):
            want = int(round(a.per_source * share))
            todo += [r for r in rows if r["split"] == split][:want]
    n_new = 0
    for r in todo:
        if r["asset_id"] in done:
            continue
        if a.budget and (time.time() - t0) / 60 > a.budget:
            break
        p = read_pair(r)
        rec = {"asset_id": r["asset_id"], "source": r["source"], "split": r["split"], "curve": r.get("sdr_curve"),
               "codec": r.get("sdr_codec"), "scene_id": r.get("scene_id")}
        areas = []
        if p is None:
            rec["skipped"] = "unreadable"
        else:
            codes, true = p
            sy, ty = s10.analytic(codes, True) @ b9.W2020, true @ b9.W2020
            k = s10.fit(sy, ty, codes.max(-1))
            if k is None:
                rec["skipped"] = "too few mid-tones"
            else:
                rec["exposure"] = k
                areas = area_rows(codes, ty, sy, k)
                rec["areas"] = len(areas)
        with fpath.open("a") as f:
            f.write(json.dumps(rec) + "\n")
        if areas:
            with rpath.open("a") as f:
                for ar in areas:
                    f.write(json.dumps({**{k_: rec[k_] for k_ in ("asset_id", "source", "split", "curve", "codec", "scene_id")}, **ar}) + "\n")
        n_new += 1
    total = len(done) + n_new
    print(f"{n_new} pairs this run, {total} of {len(todo)} done", flush=True)


def cmd_analyse(a):
    R = [json.loads(l) for l in (OUT / "regions.jsonl").read_text().splitlines() if l.strip()]
    print(f"{len(R)} areas from {len({r['asset_id'] for r in R})} pairs")
    def summ(name, rows):
        if not rows:
            return
        t = np.array([r["truth_over_shoulder_stops"] for r in rows])
        wpx = np.array([r["area_px"] for r in rows], float)
        print(f"  {name:38s} n={len(rows):5d} px={int(wpx.sum()):8d}  truth-shoulder median {np.median(t):+.2f}  "
              f"px-weighted {np.average(t, weights=wpx):+.2f}  p10 {np.percentile(t, 10):+.2f} p90 {np.percentile(t, 90):+.2f}")
    summ("all", R)
    for lo, hi in ((0, 1e-4), (1e-4, 1e-3), (1e-3, 1e-2), (1e-2, 1)):
        summ(f"area {lo:g}-{hi:g} of the frame", [r for r in R if lo <= r["area_frac"] < hi])
    for lo, hi in ((0, 0.2), (0.2, 0.8), (0.8, 1.01)):
        summ(f"clipped share {lo}-{hi}", [r for r in R if lo <= r["clipped_share"] < hi])
    for lo, hi in ((-9, 0.5), (0.5, 1.5), (1.5, 9)):
        summ(f"contrast {lo}-{hi} stops", [r for r in R if lo <= r["contrast_stops"] < hi])
    for lo, hi in ((-9, 0.3), (0.3, 1.0), (1.0, 9)):
        summ(f"falloff {lo}-{hi} stops", [r for r in R if lo <= r["falloff_stops"] < hi])
    for lo, hi in ((0, 0.1), (0.1, 0.3), (0.3, 1.1)):
        summ(f"saturation {lo}-{hi}", [r for r in R if lo <= r["sat"] < hi])
    for c in sorted({r["curve"] for r in R}):
        summ(f"curve {c}", [r for r in R if r["curve"] == c])
    for s in SOURCES:
        summ(f"source {s}", [r for r in R if r["source"] == s])


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("collect", "analyse"))
    ap.add_argument("--per-source", type=int, default=120)
    ap.add_argument("--budget", type=float, default=0.0, help="minutes")
    ap.add_argument("--path-map", action="append", default=[])
    a = ap.parse_args(argv)
    MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    s10.MAPS[:] = MAPS
    {"collect": cmd_collect, "analyse": cmd_analyse}[a.cmd](a)


if __name__ == "__main__":
    main()
