"""Step 5 of the 1.5 plan: can a rule fit the BT.1886 shoulder to each shot better than the fixed one?

The fixed BT.1886 shoulder (1.3.1) adds stops * t^3 above the knee code (165, +2 stops at white). This study
measures, on FXTD's own ACES pipeline pairs (rudra_fxtd_pipeline_20261017: BT.1886 Rec.709 SDR and ACES HDR of the
same frames; FXTD footage, clear to use), which knee and stops each shot wants, and whether a rule read from the
SDR alone predicts them. No training: a grid search per shot and a least-squares line over a few features.

  extract   per record: the SDR's max-channel video code, the clipped mask, the BT.1886 luminance and the truth's
            luminance (downscaled), cached as .npz outside the repo
  fit       per shot: the mid-tone scale (codes 50..180), then the knee and stops that best match the truth's
            log2 luminance above code 140; the SDR features; a rule fitted on the train split; the val split
            scored for: plain BT.1886 (no shoulder), the fixed shoulder, the rule, and each shot's own best

    python tools/shoulder_rule_study.py extract --family aces2.1_1000 --cache G:/rudra_training/shoulder_cache_1_5
    python tools/shoulder_rule_study.py fit --family aces2.1_1000 --cache G:/rudra_training/shoulder_cache_1_5

Caveat: the truth is an ACES HDR display render (1000 or 4000 nits), not the scene; the shoulder it asks for is
what an HDR grade of the same frame shows above SDR white, capped by that grade's peak.
"""
from __future__ import annotations

import argparse
import json
import os
import time
import zlib
from collections import defaultdict
from pathlib import Path

import cv2
import numpy as np

CORPUS = "rudra_fxtd_pipeline_20261017"
W2020 = np.array([0.2627, 0.6780, 0.0593], np.float32)
FLOOR, CEIL, WHITE = 0.005, 1e6, 203.0
FIXED = (165.0, 2.0)
KNEES = np.arange(110.0, 236.0, 5.0)
SCALE_BAND = (40, 110)     # codes for the mid-tone scale: below every knee tried
SEL_FROM = 110             # codes the error is measured on
STOPS = np.arange(0.0, 6.01, 0.25)


def local(p: str, root: Path) -> Path:
    return root / p.split(CORPUS, 1)[1].lstrip("\\/").replace("\\", "/")


def srgb_to_linear(v):
    return np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4)


def bt709_oetf(x):
    return np.where(x < 0.018, 4.5 * x, 1.099 * np.power(np.maximum(x, 0.0), 0.45) - 0.099)


def decode_log2(u16):
    span = np.log2(CEIL / FLOOR)
    norm = np.clip((u16.astype(np.float64) - 1.0) / 65534.0, 0.0, 1.0)
    return np.where(u16 == 0, 0.0, FLOOR * np.power(2.0, norm * span)) / WHITE


def records(root: Path, family: str):
    out = []
    for line in (root / "sdr_hdr_manifest.jsonl").open(encoding="utf-8"):
        r = json.loads(line)
        if r["pipeline_recipe"]["family"] == family:
            out.append(r)
    return out


def extract(a) -> None:
    root = Path(a.corpus)
    cache = Path(a.cache).expanduser()
    cache.mkdir(parents=True, exist_ok=True)
    t0 = time.monotonic()
    todo = [r for r in records(root, a.family) if not (cache / f"{r['asset_id']}.npz").exists()]
    done = 0
    for r in todo:
        if time.monotonic() - t0 > a.budget:
            break
        sdr = cv2.imread(str(local(r["sdr_path"], root)), cv2.IMREAD_UNCHANGED)
        hdr = cv2.imread(str(local(r["hdr_path"], root)), cv2.IMREAD_UNCHANGED)
        if sdr is None or hdr is None:
            continue
        f = a.scale
        sdr = cv2.resize(sdr[..., ::-1].astype(np.float32) / 65535.0, None, fx=1 / f, fy=1 / f, interpolation=cv2.INTER_AREA)
        hdr = cv2.resize(decode_log2(hdr[..., ::-1]).astype(np.float32), None, fx=1 / f, fy=1 / f, interpolation=cv2.INTER_AREA)
        disp = srgb_to_linear(sdr)
        vc = bt709_oetf(np.clip(disp, 0.0, 0.995))          # the video code each channel had
        m = vc.max(axis=-1)
        clipped = (disp.max(axis=-1) >= 0.99).astype(np.uint8)
        y1886 = (np.power(vc, 2.4) * W2020).sum(-1)
        ytrue = (hdr * W2020).sum(-1)
        np.savez_compressed(cache / f"{r['asset_id']}.npz", m=m.astype(np.float16), clipped=clipped,
                            y1886=y1886.astype(np.float32), ytrue=ytrue.astype(np.float32))
        done += 1
    print(f"extracted {done}; left {len(todo) - done}")


CAMERA = "rudra_fxtd_camera_20261016"
EVERYDAY_LOOKS = ("camera_log", "hable", "reinhard", "agx", "clip")


def extract_camera(a) -> None:
    """Everyday-look SDR from FXTD's own scene-linear camera frames (rudra_fxtd_camera_20261016, BT.2020, 1.0 = 203
    nits, real sensor highlights). Each shot is graded once per look (pipeline/sdr_render.py curves; a seeded
    exposure, contrast and white per shot and look) and written as BT.1886 video: 8-bit code = display^(1/2.4), so
    plain BT.1886 decodes the display light exactly and what is left is the look's shoulder. The truth is the scene
    light times the same exposure. ARRI K1S1, RED IPP2 and Sony s709 themselves are not here (their LUTs are not on
    the PC); camera_log stands in for them, as in the training corpus."""
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    from pipeline.sdr_render import CURVES
    root = Path(a.corpus)
    cache = Path(a.cache).expanduser()
    cache.mkdir(parents=True, exist_ok=True)
    recs = [json.loads(l) for l in (root / "sdr_hdr_manifest.jsonl").open(encoding="utf-8")]
    by_scene = defaultdict(list)
    for r in recs:
        by_scene[r["scene_id"]].append(r)
    picked = []
    for scene, rs in sorted(by_scene.items()):
        rs.sort(key=lambda r: r["frame_index"])
        step = max(1, len(rs) // a.frames_per_shot)
        picked += rs[::step][: a.frames_per_shot]
    t0 = time.monotonic()
    todo = [r for r in picked if not (cache / f"cam_{r['asset_id']}.npz").exists()]
    done = 0
    for r in todo:
        if time.monotonic() - t0 > a.budget:
            break
        hdr = cv2.imread(str(root / "hdr" / r["hdr_path"].replace("\\", "/").rsplit("/", 1)[-1]), cv2.IMREAD_UNCHANGED)
        if hdr is None:
            continue
        f = a.scale
        lin = cv2.resize(decode_log2(hdr[..., ::-1]).astype(np.float32), None, fx=1 / f, fy=1 / f, interpolation=cv2.INTER_AREA)
        out = {}
        for i, look in enumerate(EVERYDAY_LOOKS):
            rng = np.random.default_rng(zlib.crc32(f"{r['scene_id']}/{look}".encode()))
            ev = float(rng.uniform(-1.0, 1.0))
            contrast = float(rng.uniform(0.8, 1.25))
            white = float(rng.uniform(4.0, 16.0))
            x = np.maximum(lin, 0.0) * 2.0 ** ev
            disp = CURVES[look](x, white=white, contrast=contrast)
            code = np.clip(np.rint(np.power(np.clip(disp, 0.0, 1.0), 1.0 / 2.4) * 255.0), 0, 255) / 255.0
            out[f"{look}_m"] = code.max(axis=-1).astype(np.float16)
            out[f"{look}_clipped"] = (code.max(axis=-1) >= 1.0).astype(np.uint8)
            out[f"{look}_y1886"] = (np.power(code, 2.4) * W2020).sum(-1).astype(np.float32)
            out[f"{look}_ytrue"] = (x * W2020).sum(-1).astype(np.float32)
        np.savez_compressed(cache / f"cam_{r['asset_id']}.npz", **out)
        done += 1
    print(f"extracted {done}; left {len(todo) - done}")


def load_camera_shots(a):
    """(scene/look, split) -> lists of (m, clipped, y1886, ytrue) arrays, from extract_camera's cache."""
    root = Path(a.corpus)
    cache = Path(a.cache).expanduser()
    shots = defaultdict(list)
    for line in (root / "sdr_hdr_manifest.jsonl").open(encoding="utf-8"):
        r = json.loads(line)
        p = cache / f"cam_{r['asset_id']}.npz"
        if not p.exists():
            continue
        z = np.load(p)
        for look in EVERYDAY_LOOKS:
            shots[(f"{r['scene_id']}/{look}", r["split"])].append(
                (z[f"{look}_m"], z[f"{look}_clipped"], z[f"{look}_y1886"], z[f"{look}_ytrue"]))
    return shots


def shoulder(m, knee, stops):
    if stops == 0 or knee >= 255.0:   # no shoulder: never 0/0 on a clipped pixel (PR #109 review)
        return np.zeros_like(np.asarray(m, np.float32))
    t = np.clip((m - knee / 255.0) / (1.0 - knee / 255.0), 0.0, 1.0)
    return stops * t ** 3


def features(m, clipped):
    n = m.size
    clip_share = clipped.sum() / n
    hi_share = (m >= 200 / 255.0).sum() / n
    top = np.sort(m.ravel())[-max(1, n // 100):]
    return {"clip_share": float(clip_share), "hi_share": float(hi_share),
            "hardness": float(clip_share / hi_share) if hi_share > 0 else 0.0,
            "top1_code": float(top.mean() * 255.0)}


def fit(a) -> None:
    root = Path(a.corpus)
    cache = Path(a.cache).expanduser()
    if a.source == "camera":
        shots = load_camera_shots(a)
    else:
        shots = defaultdict(list)
        for r in records(root, a.family):
            p = cache / f"{r['asset_id']}.npz"
            if p.exists():
                z = np.load(p)
                shots[(r["scene_id"], r["split"])].append((z["m"], z["clipped"], z["y1886"], z["ytrue"]))
    rows = []
    for (scene, split), frames in sorted(shots.items()):
        m, c, pred, true = (np.concatenate([np.asarray(f[i], np.float32).ravel() for f in frames]) for i in range(4))
        paths = frames
        mid = (m >= SCALE_BAND[0] / 255.0) & (m <= SCALE_BAND[1] / 255.0) & (pred > 0) & (true > 0)
        sel = (m >= SEL_FROM / 255.0) & (pred > 0) & (true > 0)
        if mid.sum() < 200 or sel.sum() < 200:
            continue
        scale = float(np.median(true[mid] / pred[mid]))
        g = np.log2(true[sel] / (scale * pred[sel]))   # the stops the truth holds over plain BT.1886
        ms = m[sel]

        def err(k, s):
            return float(np.mean(np.abs(g - shoulder(ms, k, s))))
        best = min(((err(k, s), k, s) for k in KNEES for s in STOPS), key=lambda b: b[0])
        rows.append({"scene": scene, "split": split, "frames": len(frames), "scale": scale,
                     "best_knee": float(best[1]), "best_stops": float(best[2]), "err_best": best[0],
                     "err_plain": err(165.0, 0.0), "err_fixed": err(*FIXED), "g": g, "ms": ms, **features(m, c)})
    train = [r for r in rows if r["split"] == "train"]
    val = [r for r in rows if r["split"] != "train"]
    knee = float(np.median([r["best_knee"] for r in train]))

    def X(r):
        return [1.0, np.log10(max(r["clip_share"], 1e-5)), r["hardness"], (r["top1_code"] - 230.0) / 25.0]
    for r in rows:
        r["stops_at_knee"] = float(min(STOPS, key=lambda s: float(np.mean(np.abs(r["g"] - shoulder(r["ms"], knee, s))))))
    A = np.array([X(r) for r in train]); y = np.array([r["stops_at_knee"] for r in train])
    coef, *_ = np.linalg.lstsq(A, y, rcond=None)
    for r in rows:
        s = float(np.clip(np.dot(coef, X(r)), 0.0, 6.0))
        r["rule_stops"] = s
        r["err_rule"] = float(np.mean(np.abs(r["g"] - shoulder(r["ms"], knee, s))))
        r["err_fixed_knee_best_const"] = 0.0

    def mean(rs, k):
        return float(np.mean([r[k] for r in rs])) if rs else float("nan")
    const = float(np.median([r["stops_at_knee"] for r in train]))
    for r in rows:
        r["err_const"] = float(np.mean(np.abs(r["g"] - shoulder(r["ms"], knee, const))))
    lines = [f"# Rule-based BT.1886 shoulder: study on {CAMERA + ' (everyday looks)' if a.source == 'camera' else CORPUS + ', family ' + a.family}", "",
             f"Shots: {len(train)} train, {len(val)} val. Error = mean |log2(truth / (scale x model))| in stops over pixels "
             f"with max video code >= {SEL_FROM}, after the mid-tone scale (codes {SCALE_BAND[0]}..{SCALE_BAND[1]}). Fixed shoulder: knee {FIXED[0]:.0f}, "
             f"{FIXED[1]} stops. Best constant: knee {knee:.0f}, {const} stops (train median). Rule: knee {knee:.0f}; "
             f"stops = {coef[0]:.3f} {coef[1]:+.3f} log10(clipped share) {coef[2]:+.3f} hardness {coef[3]:+.3f} "
             f"(top-1% code - 230)/25, clamped to 0..6.", "",
             "| Split | Plain BT.1886 | Fixed shoulder | Best constant | Rule | Each shot's best |",
             "| --- | --- | --- | --- | --- | --- |"]
    for name, rs in (("train", train), ("val", val)):
        lines.append(f"| {name} | {mean(rs, 'err_plain'):.3f} | {mean(rs, 'err_fixed'):.3f} | {mean(rs, 'err_const'):.3f} | "
                     f"{mean(rs, 'err_rule'):.3f} | {mean(rs, 'err_best'):.3f} |")
    if a.source == "camera":
        lines += ["", "By look (val): plain / fixed / best constant / rule / per-shot best", ""]
        for look in EVERYDAY_LOOKS:
            rs = [r for r in val if r["scene"].endswith("/" + look)]
            lines.append(f"- {look}: {mean(rs, 'err_plain'):.3f} / {mean(rs, 'err_fixed'):.3f} / {mean(rs, 'err_const'):.3f} / {mean(rs, 'err_rule'):.3f} / {mean(rs, 'err_best'):.3f} ({len(rs)} shots)")
    better = sum(r["err_rule"] < r["err_fixed"] for r in val)
    lines += ["", f"Val shots where the rule beats the fixed shoulder: {better} of {len(val)}.", "",
              "| Shot | Split | Best knee | Best stops | Rule stops | Clipped share | Hardness | Top-1% code | Err fixed | Err rule | Err best |",
              "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
    for r in sorted(rows, key=lambda r: (r["split"], r["scene"])):
        lines.append(f"| {r['scene']} | {r['split']} | {r['best_knee']:.0f} | {r['best_stops']:.2f} | {r['rule_stops']:.2f} | "
                     f"{r['clip_share']:.4f} | {r['hardness']:.2f} | {r['top1_code']:.0f} | {r['err_fixed']:.3f} | "
                     f"{r['err_rule']:.3f} | {r['err_best']:.3f} |")
    out = Path(a.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text("\n".join(lines) + "\n", encoding="utf-8")
    out.with_suffix(".json").write_text(json.dumps({"family": a.family, "knee": knee, "const_stops": const, "coef": coef.tolist(),
                                                    "features": ["1", "log10(clip_share)", "hardness", "(top1_code-230)/25"]}, indent=1))
    print("\n".join(lines[:12]))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("stage", choices=["extract", "extract-camera", "fit"])
    ap.add_argument("--source", choices=["pipeline", "camera"], default="pipeline")
    ap.add_argument("--frames-per-shot", type=int, default=6)
    ap.add_argument("--corpus", default=os.path.expanduser(f"~/mnt/datasets/corpora/{CORPUS}"))
    ap.add_argument("--family", default="aces2.1_1000")
    ap.add_argument("--cache", default="~/mnt/rudra_training/shoulder_cache_1_5")
    ap.add_argument("--scale", type=int, default=4)
    ap.add_argument("--budget", type=float, default=150.0)
    ap.add_argument("--out", default="reports/shoulder_rule_1_5.md")
    a = ap.parse_args(argv)
    if a.stage == "extract-camera" or (a.stage == "fit" and a.source == "camera"):
        if a.corpus.endswith(CORPUS):
            a.corpus = a.corpus[: -len(CORPUS)] + CAMERA
    {"extract": extract, "extract-camera": extract_camera, "fit": fit}[a.stage](a)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
