#!/usr/bin/env python3
"""1.5 Step 16: per shot, which open SDR curve made the footage, from the SDR alone; then its exact inverse
(configs/experiments/step16_source_curve_1_5.json; the inverses are tools/step16_curves.py).

Development uses the training pairs' train and val splits only. The test splits, Meridian and the check shots are
read only by `score`, `meridian` and `flicker`, and those refuse to run until `freeze` has written the detector's
SHA-256 into the registration.

    python tools/step16_source_curve.py collect --split train [--shard 0/4] [--budget 170] [--path-map G:\\=/mnt/g/]
    python tools/step16_source_curve.py collect --split val   [--shard 0/4]
    python tools/step16_source_curve.py fit                    # train -> detector; val -> C, threshold, parameters
    python tools/step16_source_curve.py freeze                 # writes the detector's SHA-256 into the registration
    python tools/step16_source_curve.py score   [--shard 0/4]  # test splits: gate parts (1), (2), (5)
    python tools/step16_source_curve.py meridian               # compare_set_step10 frozen frames: part (3)
    python tools/step16_source_curve.py flicker --video D:\\video   # check shots: part (4)
    python tools/step16_source_curve.py report [--write-registration]

A unit is what the detector decides on: a shot (Netflix, FXTD), a clip (moves) or a still pair (Poly Haven crops
each carry their own recipe). Features are computed on up to 3 frames of the unit at 960 wide and averaged; in
`collect` every candidate inverse is also scored on the unit's middle frame at 480 wide (Step 9's width), so `fit`
can choose parameters and the fallback threshold without reading pixels again. collect / score are resumable and
can run as shards in parallel (one output file per shard).

The detector: a multinomial logistic regression on standardised features (numpy forward pass, so the engine can
carry it), one class per (curve, display encoding) seen in training; each class undoes its curve with one
parameter chosen on the training units. Below a probability threshold (chosen on val) it falls back to the 1.5
shoulder. Its reason names the probability and the three features that pushed hardest for the choice.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
import time
import zlib
from collections import Counter, defaultdict
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))
import step9_baselines as b9  # noqa: E402
import step10_baselines as s10  # noqa: E402
import step16_curves as sc  # noqa: E402

CORPUS = "G:\\datasets\\corpora\\rudra_1_5_mix2"
EXP = REPO / "configs" / "experiments" / "step16_source_curve_1_5.json"
OUT = REPO / "reports" / "step16"
MODEL = REPO / "models" / "step16_detector.json"
FEAT_WIDTH, SCORE_WIDTH, TEST_WIDTH = 960, 480, 960
FRAMES_PER_UNIT = 3
SOURCES = {   # manifest, HDR primaries (as Step 9 / 10 / 13 read them)
    "polyhaven": ("polyhaven_stills_manifest.jsonl", "709"),
    "netflix": ("netflix_open_manifest.jsonl", "2020"),        # train: Nocturne; test: Meridian (no val)
    "fxtd": ("fxtd_camera/sdr_hdr_manifest.jsonl", "2020"),
    "moves": ("moves/video_manifest_split.jsonl", "709"),
}
MAPS: list = []
SHOULDER = {"curve": "shoulder", "param": None, "oetf": "bt1886"}


def P(p: str) -> str:
    return b9.remap(p, MAPS)


# ================================================================================================ features
FEATURES = ("top255", "top250", "top240", "top230", "top200", "pile255", "tail", "p999", "sat_mid", "sat_nw",
            "sat_drop", "allclip", "minclip", "warm_nw", "green_nw", "dark2", "dark8", "p005", "p02", "toe",
            "med", "p10", "p90", "grad_ratio", "flat255", "has_nw")
FEATURE_TEXT = {
    "top255": "share of the picture at code 255", "top250": "share at code 250 and up",
    "top240": "share at code 240 and up", "top230": "share at code 230 and up", "top200": "share at code 200 and up",
    "pile255": "pile-up at 255 against the codes just below (a hard clip piles up)",
    "tail": "how the highlights crowd toward white (a shoulder crowds them)",
    "p999": "the brightest code reached", "sat_mid": "colour in the mid-tones",
    "sat_nw": "colour left near white", "sat_drop": "how much colour fades toward white",
    "allclip": "all three channels clipping together", "minclip": "the lowest channel where the brightest clips",
    "warm_nw": "warm (red over blue) near white", "green_nw": "green bias near white",
    "dark2": "share of the picture at codes 0-2", "dark8": "share at codes 0-8", "p005": "the darkest 0.5 % code",
    "p02": "the darkest 2 % code", "toe": "the shape of the toe (codes 1-8 against 9-24)",
    "med": "the median code", "p10": "the 10 % code", "p90": "the 90 % code",
    "grad_ratio": "detail kept near white against the upper mid-tones",
    "flat255": "flat areas at 255", "has_nw": "whether anything is near white",
}


def frame_features(codes: np.ndarray) -> dict:
    """What the SDR alone shows (codes float 0..1, (H, W, 3)). Deterministic; no randomness anywhere."""
    m = codes.max(-1)
    n = codes.min(-1)
    m8 = np.rint(m * 255.0).astype(np.int32)
    n8 = np.rint(n * 255.0).astype(np.int32)
    N = float(m8.size)
    hist = np.bincount(m8.ravel(), minlength=256).astype(np.float64) / N
    lf = lambda v: float(np.log10(v + 1e-5))
    cum = hist[::-1].cumsum()[::-1]                       # share at code >= k
    f = {"top255": lf(hist[255]), "top250": lf(cum[250]), "top240": lf(cum[240]), "top230": lf(cum[230]),
         "top200": lf(cum[200])}
    f["pile255"] = float(np.log2((hist[255] + 1e-5) / (hist[245:255].mean() + 1e-5)))
    f["tail"] = float(np.log2((hist[230:250].mean() + 1e-6) / (hist[200:220].mean() + 1e-6)))
    f["p999"] = float(np.searchsorted(np.cumsum(hist), 0.999) / 255.0)
    sat = np.where(m > 1e-4, (m - n) / np.maximum(m, 1e-4), 0.0)
    mid = (m8 >= 100) & (m8 <= 180)
    nw = (m8 >= 230) & (m8 <= 254)
    f["sat_mid"] = float(sat[mid].mean()) if mid.any() else 0.0
    f["sat_nw"] = float(sat[nw].mean()) if nw.any() else f["sat_mid"]
    f["sat_drop"] = f["sat_mid"] - f["sat_nw"]
    top = m8 >= 254
    f["allclip"] = float((n8[top] >= 250).mean()) if top.any() else 0.0
    f["minclip"] = float(n[top].mean()) if top.any() else 1.0
    if nw.any():
        c = codes[nw]
        mx = np.maximum(c.max(-1), 1e-4)
        f["warm_nw"] = float(((c[:, 0] - c[:, 2]) / mx).mean())
        f["green_nw"] = float(((c[:, 1] - 0.5 * (c[:, 0] + c[:, 2])) / mx).mean())
    else:
        f["warm_nw"] = f["green_nw"] = 0.0
    f["dark2"], f["dark8"] = lf(hist[:3].sum()), lf(hist[:9].sum())
    cdf = np.cumsum(hist)
    f["p005"] = float(np.searchsorted(cdf, 0.005) / 255.0)
    f["p02"] = float(np.searchsorted(cdf, 0.02) / 255.0)
    f["toe"] = float(np.log2((hist[1:9].mean() + 1e-6) / (hist[9:25].mean() + 1e-6)))
    y = codes @ np.array([0.2126, 0.7152, 0.0722], np.float32)
    f["p10"], f["med"], f["p90"] = (float(v) for v in np.percentile(y, [10, 50, 90]))
    gx = np.abs(np.diff(m, axis=1, append=m[:, -1:]))
    gy = np.abs(np.diff(m, axis=0, append=m[-1:, :]))
    g = gx + gy
    upper = (m8 >= 150) & (m8 <= 200)
    gn = float(g[nw].mean()) if nw.any() else 0.0
    gu = float(g[upper].mean()) if upper.any() else 0.0
    f["grad_ratio"] = float(np.log2((gn + 1e-5) / (gu + 1e-5)))
    at255 = m8 >= 255
    f["flat255"] = float((g[at255] == 0).mean()) if at255.any() else 0.0
    f["has_nw"] = float(nw.mean() > 1e-4)
    return f


def unit_features(frames: list[np.ndarray]) -> dict:
    fs = [frame_features(c) for c in frames]
    return {k: float(np.mean([f[k] for f in fs])) for k in FEATURES}


# ================================================================================================ data
def rows_of(source: str, split: str) -> list[dict]:
    """The units of one source and split: {unit, scene, source, primaries, frames: [(sdr, hdr)], recipe}."""
    man, prim = SOURCES[source]
    mpath = Path(P(CORPUS + "\\" + man.replace("/", "\\")))
    root = mpath.parent
    rows = [json.loads(l) for l in mpath.read_text(encoding="utf-8").splitlines() if l.strip()]
    units: dict[str, dict] = {}
    for r in rows:
        if r.get("split") != split or r.get("excluded"):
            continue
        title = (r.get("title") or r.get("asset_id") or "").lower()
        if source == "netflix" and "meridian" in title and split != "test":
            continue                                   # Meridian is held out: test only, never development
        if source == "moves":
            stems = [Path(p.replace("\\", "/")).stem for p in r["sdr_frames"]]
            units[r["clip_id"]] = {"unit": r["clip_id"], "scene": r["scene_id"],
                                   "frames": list(zip(r["sdr_frames"], r["hdr_frames"])),
                                   "meta": [str(root / "meta" / f"{s}.json") for s in stems]}
            continue
        key = r["asset_id"] if source == "polyhaven" else (r.get("shot") and f"{r['scene_id']}|{r['shot']}") or r["scene_id"]
        u = units.setdefault(key, {"unit": key, "scene": r.get("scene_id") or key, "frames": [], "meta": [],
                                   "recipes": []})
        u["frames"].append((r["sdr_path"], r["hdr_path"]))
        if r.get("sdr_render"):
            u["recipes"].append(r["sdr_render"])
        elif r.get("metadata_path"):
            u["meta"].append(r["metadata_path"])
    out = []
    for u in units.values():
        fr = sorted(u["frames"], key=lambda t: t[0])
        k = min(FRAMES_PER_UNIT, len(fr))
        u["frames"] = [fr[round(i * (len(fr) - 1) / max(k - 1, 1))] for i in range(k)]
        out.append({**u, "source": source, "primaries": prim, "split": split})
    out.sort(key=lambda u: zlib.crc32(str(u["unit"]).encode()))   # a spread order, not the manifest's runs
    return out


def recipe_of(u: dict) -> tuple[dict | None, bool]:
    """The unit's recipe and whether its frames disagree (a shot is graded once; checked, not assumed)."""
    recs = list(u.get("recipes") or [])
    for m in u.get("meta") or []:
        try:
            recs.append(json.loads(Path(P(m)).read_text(encoding="utf-8"))["sdr_render"])
        except (OSError, KeyError, json.JSONDecodeError):
            pass
    if not recs:
        return None, False
    ids = [sc.candidate_id(sc.candidate_of_recipe(r)) if r.get("path") in sc.FAMILIES else r.get("path") for r in recs]
    top = Counter(ids).most_common(1)[0][0]
    return recs[ids.index(top)], len(set(ids)) > 1


_STORAGE: dict = {}


def read_frame(sdr_path: str, hdr_path: str | None, primaries: str, width: int):
    sdr = cv2.imread(P(sdr_path), cv2.IMREAD_COLOR)
    if sdr is None:
        return None
    h, w = sdr.shape[:2]
    size = (width, max(1, round(h * width / w)))
    codes = cv2.resize(sdr[..., ::-1].astype(np.float32) / 255.0, size, interpolation=cv2.INTER_AREA)
    if hdr_path is None:
        return codes, None
    hdr = cv2.imread(P(hdr_path), cv2.IMREAD_UNCHANGED)
    if hdr is None:
        return None
    root = Path(P(hdr_path)).parent.parent
    if root not in _STORAGE:
        _STORAGE[root] = b9.storage_for(root)
    lin = b9.decode_hdr_u16(hdr[..., ::-1], _STORAGE[root]).astype(np.float32)
    lin = cv2.resize(lin, size, interpolation=cv2.INTER_AREA)
    if primaries == "709":
        lin = lin @ s10.M709_2020.T
    return codes, np.maximum(lin, 0.0) * 203.0                     # truth: BT.2020 nits


def score_pred(pred709: np.ndarray, codes: np.ndarray, true2020: np.ndarray) -> dict | None:
    """Step 9 / 10's scoring: luminance PU21-PSNR at -3 / +3 EV after one exposure fitted on codes 40-110."""
    py = (pred709 @ s10.M709_2020.T) @ b9.W2020
    ty = true2020 @ b9.W2020
    m = codes.max(-1)
    k = s10.fit(py, ty, m)
    if k is None:
        return None
    r = b9.score(py * k, ty, m)
    return {"pu_-3ev": r["pu_-3ev"], "pu_+3ev": r["pu_+3ev"], "stops_above_140": r["stops_above_140"]}


# ================================================================================================ detector
class Detector:
    def __init__(self, d: dict):
        self.d = d
        self.mean = np.asarray(d["mean"], np.float64)
        self.std = np.asarray(d["std"], np.float64)
        self.W = np.asarray(d["W"], np.float64)
        self.b = np.asarray(d["b"], np.float64)
        self.classes = d["classes"]

    @staticmethod
    def load(path: Path = MODEL) -> "Detector":
        return Detector(json.loads(path.read_text(encoding="utf-8")))

    def probs(self, feats: dict) -> np.ndarray:
        z = (np.array([feats[k] for k in self.d["features"]]) - self.mean) / self.std
        logit = self.W @ z + self.b
        e = np.exp(logit - logit.max())
        return e / e.sum()

    def decide(self, feats: dict) -> dict:
        """{candidate, curve, prob, fallback, reason}: the shot's inverse and why."""
        p = self.probs(feats)
        i = int(np.argmax(p))
        cls = self.classes[i]
        z = (np.array([feats[k] for k in self.d["features"]]) - self.mean) / self.std
        contrib = z * (self.W[i] - self.W.mean(0))
        top = np.argsort(-contrib)[:3]
        why = "; ".join(f"{FEATURE_TEXT[self.d['features'][j]]} ({feats[self.d['features'][j]]:.3g})" for j in top)
        label = cls["label"]
        if p[i] < self.d["threshold"]:
            return {"candidate": sc.candidate_id(SHOULDER), "curve": "shoulder", "prob": float(p[i]), "fallback": True,
                    "best": cls["candidate"],
                    "reason": f"Not sure enough (best guess {label}, {p[i]:.0%}, under {self.d['threshold']:.0%}): "
                              f"BT.1886 shoulder, the 1.5 default."}
        return {"candidate": cls["candidate"], "curve": cls["curve"], "prob": float(p[i]), "fallback": False,
                "reason": f"{label} ({p[i]:.0%}): {why}."}


LABELS = {"aces1": "ACES 1 SDR", "aces2": "ACES 2.0 SDR", "bt2390": "BT.2390 tone mapped", "hable": "Hable filmic",
          "reinhard": "Reinhard", "agx": "AgX-like", "clip": "plain clip (BT.1886)", "camera_log": "camera log look"}


def _softmax_fit(X, y, n_classes, l2, iters=500):
    """Multinomial logistic regression, L2, by L-BFGS (scipy) from zeros: deterministic for the same data."""
    from scipy.optimize import minimize
    n, k = X.shape
    Y = np.eye(n_classes)[y]

    def f(w):
        W, b = w[:n_classes * k].reshape(n_classes, k), w[n_classes * k:]
        L = X @ W.T + b
        L -= L.max(1, keepdims=True)
        lse = np.log(np.exp(L).sum(1))
        loss = -(Y * (L - lse[:, None])).sum() / n + 0.5 * l2 * (W * W).sum()
        Pm = np.exp(L - lse[:, None])
        G = (Pm - Y) / n
        return loss, np.concatenate([(G.T @ X + l2 * W).ravel(), G.sum(0)])

    r = minimize(f, np.zeros(n_classes * k + n_classes), jac=True, method="L-BFGS-B", options={"maxiter": iters})
    return r.x[:n_classes * k].reshape(n_classes, k), r.x[n_classes * k:]


# ================================================================================================ commands
def _out(name: str, shard) -> Path:
    OUT.mkdir(parents=True, exist_ok=True)
    return OUT / (f"{name}.jsonl" if shard is None else f"{name}_s{shard[0]}of{shard[1]}.jsonl")


def _read_jsonl(pattern: str) -> list[dict]:
    rows = []
    for p in sorted(OUT.glob(pattern)):
        rows += [json.loads(l) for l in p.read_text(encoding="utf-8").splitlines() if l.strip()]
    last = {}
    for r in rows:
        last[r["unit"]] = r
    return list(last.values())


def _shard_of(a):
    if not a.shard:
        return None
    i, n = (int(v) for v in a.shard.split("/"))
    return i, n


def _units(split: str, shard, per_source: int = 0) -> list[dict]:
    us = []
    for src in SOURCES:
        rs = rows_of(src, split)
        us += rs[:per_source] if per_source else rs
    if shard:
        us = [u for u in us if zlib.crc32(str(u["unit"]).encode()) % shard[1] == shard[0]]
    return us


def cmd_collect(a):
    if a.split not in ("train", "val"):
        sys.exit("collect reads the train and val splits only (development); the test splits are for `score`")
    if not sc.ocio_ok():
        sys.exit("PyOpenColorIO with the ACES built-in configs is needed (the aces1 / aces2 inverses)")
    shard = _shard_of(a)
    out = _out(f"collect_{a.split}", shard)
    done = {json.loads(l)["unit"] for l in out.read_text(encoding="utf-8").splitlines() if l.strip()} if out.exists() else set()
    cands = sc.candidates()
    t0, n = time.time(), 0
    todo = [u for u in _units(a.split, shard, a.per_source) if u["unit"] not in done]
    with out.open("a", encoding="utf-8") as f:
        for u in todo:
            if a.budget and (time.time() - t0) / 60 > a.budget:
                break
            rec, mixed = recipe_of(u)
            row = {"unit": u["unit"], "scene": u["scene"], "source": u["source"], "split": a.split,
                   "path": rec.get("path") if rec else None, "mixed": mixed}
            if rec is None or rec.get("path") not in sc.FAMILIES:
                row["skipped"] = "no recipe" if rec is None else f"path {rec.get('path')} is not an open curve"
            else:
                truth = sc.candidate_of_recipe(rec)
                row.update({"truth": sc.candidate_id(truth), "curve": truth["curve"], "oetf": truth["oetf"],
                            "graded": bool(rec.get("grade")), "codec": (rec.get("damage") or {}).get("codec")})
                frames = [read_frame(s, None, u["primaries"], FEAT_WIDTH) for s, _ in u["frames"]]
                frames = [fr[0] for fr in frames if fr is not None]
                if not frames:
                    row["skipped"] = "unreadable"
                else:
                    row["features"] = unit_features(frames)
                    s, h = u["frames"][len(u["frames"]) // 2]
                    fr = read_frame(s, h, u["primaries"], SCORE_WIDTH)
                    if fr is not None:
                        codes, true = fr
                        scores = {}
                        for c in cands + [truth]:
                            r = score_pred(sc.invert(codes, c), codes, true)
                            if r is not None:
                                scores[sc.candidate_id(c)] = [round(r["pu_-3ev"], 4), round(r["pu_+3ev"], 4)]
                        row["scores"] = scores
                        row["truth_score"] = scores.get(sc.candidate_id(truth))
            f.write(json.dumps(row) + "\n")
            f.flush()
            n += 1
    left = len(todo) - n
    print(f"{a.split}{'' if not shard else f' shard {shard[0]}/{shard[1]}'}: {n} units this run, "
          + ("all units collected" if left == 0 else f"{left} left: run again"), flush=True)
    return 0


def _matrix(rows):
    X = np.array([[r["features"][k] for k in FEATURES] for r in rows], np.float64)
    return X


def _class_key(r) -> str:
    return r["curve"] if r["curve"] not in ("hable", "agx", "reinhard") else f"{r['curve']}:{r['oetf']}"


def _macro(rows, chosen) -> tuple[float, dict]:
    per = defaultdict(list)
    for r, c in zip(rows, chosen):
        per[r["curve"]].append(sc.detection_right(sc.parse_candidate(c), sc.parse_candidate(r["truth"])))
    acc = {k: float(np.mean(v)) for k, v in per.items()}
    gated = [acc[k] for k in sc.GATED_CURVES if k in acc]
    return (float(np.mean(gated)) if gated else 0.0), acc


def cmd_fit(a):
    tr = [r for r in _read_jsonl("collect_train*.jsonl") if "features" in r]
    va = [r for r in _read_jsonl("collect_val*.jsonl") if "features" in r]
    if not tr or not va:
        sys.exit("collect train and val first")
    keys = sorted({_class_key(r) for r in tr})
    # each class's inverse: the candidate of its curve (and encoding) with the best mean PU21 (-3 and +3 EV) on
    # the training units of that class
    classes = []
    for k in keys:
        curve, _, oetf = k.partition(":")
        oetf = oetf or "bt1886"
        rs = [r for r in tr if _class_key(r) == k and r.get("scores")]
        cands = [c for c in sc.candidates() if c["curve"] == curve and c["oetf"] == oetf]
        best = max(cands, key=lambda c: np.mean([np.mean(r["scores"][sc.candidate_id(c)]) for r in rs
                                                 if sc.candidate_id(c) in r["scores"]] or [-1e9]))
        classes.append({"key": k, "curve": curve, "oetf": oetf, "candidate": sc.candidate_id(best),
                        "label": LABELS[curve] + (" (sRGB)" if oetf == "srgb" else ""), "train_units": len(rs)})
    idx = {c["key"]: i for i, c in enumerate(classes)}
    Xtr, ytr = _matrix(tr), np.array([idx[_class_key(r)] for r in tr])
    Xva = _matrix(va)
    mean, std = Xtr.mean(0), Xtr.std(0)
    std = np.where(std > 1e-9, std, 1.0)
    Ztr, Zva = (Xtr - mean) / std, (Xva - mean) / std
    # class weights: balance the classes so a rare curve is not drowned (the gate macro-averages over curves)
    counts = np.bincount(ytr, minlength=len(classes)).astype(float)
    wts = (len(ytr) / (len(classes) * np.maximum(counts, 1)))[ytr]
    rep = np.repeat(np.arange(len(ytr)), np.maximum(1, np.rint(wts * 2).astype(int)))   # integer reweighting
    best = None
    for l2 in (1e-3, 3e-3, 1e-2, 3e-2, 1e-1):
        W, b = _softmax_fit(Ztr[rep], ytr[rep], len(classes), l2)
        d = {"features": list(FEATURES), "mean": mean.tolist(), "std": std.tolist(), "W": W.tolist(), "b": b.tolist(),
             "classes": classes, "threshold": 0.0}
        det = Detector(d)
        probs = np.array([det.probs(r["features"]) for r in va])
        macro, _ = _macro(va, [classes[i]["candidate"] for i in probs.argmax(1)])
        print(f"  l2 {l2:g}: val macro detection (no fallback) {macro:.3f}")
        if best is None or macro > best[0] + 1e-9:
            best = (macro, l2, d, probs)
    macro0, l2, d, probs = best
    # the fallback threshold on val: the largest PU21 -3 EV gain over the shoulder with macro detection >= 0.85;
    # if no threshold reaches 0.85, the best macro detection
    sh = sc.candidate_id(SHOULDER)
    table = []
    for th in np.round(np.arange(0.0, 0.951, 0.05), 2):
        chosen = [classes[i]["candidate"] if p[i] >= th else sh for p, i in zip(probs, probs.argmax(1))]
        macro, _ = _macro(va, chosen)
        gains = [r["scores"][c][0] - r["scores"][sh][0] for r, c in zip(va, chosen)
                 if r.get("scores") and c in r["scores"] and sh in r["scores"]]
        table.append({"threshold": float(th), "macro": macro, "pu_-3ev_gain": float(np.mean(gains)) if gains else 0.0,
                      "fallback_share": float(np.mean([c == sh for c in chosen]))})
    ok = [t for t in table if t["macro"] >= 0.85]
    pick = max(ok, key=lambda t: (t["pu_-3ev_gain"], t["threshold"])) if ok else max(table, key=lambda t: (t["macro"], -t["threshold"]))
    d["threshold"] = pick["threshold"]
    d["fit"] = {"l2": l2, "train_units": len(tr), "val_units": len(va), "val_macro_no_fallback": macro0,
                "threshold_rule": "largest val PU21 -3 EV gain over the shoulder with val macro detection >= 0.85; "
                                  "else the best val macro detection", "threshold_table": table,
                "date": time.strftime("%Y-%m-%d")}
    MODEL.parent.mkdir(parents=True, exist_ok=True)
    MODEL.write_text(json.dumps(d, indent=1) + "\n", encoding="utf-8")
    det = Detector(d)
    dec = [det.decide(r["features"]) for r in va]
    macro, per = _macro(va, [x["candidate"] for x in dec])
    L = ["# Step 16 detector, development (train -> fit, val -> choices)", "",
         f"Train units {len(tr)}, val units {len(va)}; L2 {l2:g}; threshold {d['threshold']:.2f} "
         f"(val fallback share {pick['fallback_share']:.0%}).", "",
         "| class | inverse (chosen on train) | train units |", "|---|---|---|"]
    L += [f"| {c['label']} | {c['candidate']} | {c['train_units']} |" for c in classes]
    L += ["", f"**Val: macro detection {macro:.3f} over the registered curves** (gate asks >= 0.85 on test).", "",
          "| curve | val units | right |", "|---|---|---|"]
    L += [f"| {k} | {sum(r['curve'] == k for r in va)} | {v:.2f} |" for k, v in sorted(per.items())]
    L += ["", "| threshold | val macro | val PU21 -3 EV gain over shoulder (dB) | fallback share |", "|---|---|---|---|"]
    L += [f"| {t['threshold']:.2f} | {t['macro']:.3f} | {t['pu_-3ev_gain']:+.3f} | {t['fallback_share']:.0%} |" for t in table]
    oracle = [r["truth_score"][0] - r["scores"][sh][0] for r in va if r.get("truth_score") and sh in r.get("scores", {})]
    if oracle:
        L += ["", f"Ceiling on val (each unit's own exact inverse against the shoulder, PU21 -3 EV): {np.mean(oracle):+.3f} dB."]
    (OUT / "fit.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    print(f"\nwritten {MODEL.relative_to(REPO)}; review reports/step16/fit.md, then `freeze` before any test scoring")
    return 0


def _sha(p: Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()


def cmd_freeze(a):
    if not MODEL.is_file():
        sys.exit("fit first")
    reg = json.loads(EXP.read_text(encoding="utf-8"))
    sha = _sha(MODEL)
    fz = reg.get("frozen_detector")
    if fz and fz["sha256"] != sha:
        sys.exit("a different detector is already frozen in the registration: stop and look into it before going on")
    if not fz:
        d = json.loads(MODEL.read_text(encoding="utf-8"))
        reg["frozen_detector"] = {"frozen": time.strftime("%Y-%m-%d"), "file": "models/step16_detector.json",
                                  "sha256": sha, "threshold": d["threshold"],
                                  "classes": {c["key"]: c["candidate"] for c in d["classes"]},
                                  "note": "frozen after development on train/val only, before any test, Meridian or "
                                          "check-shot scoring"}
        EXP.write_text(json.dumps(reg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"frozen: {sha}")
    return 0


def _frozen() -> Detector:
    reg = json.loads(EXP.read_text(encoding="utf-8"))
    fz = reg.get("frozen_detector")
    if not fz or not MODEL.is_file() or _sha(MODEL) != fz["sha256"]:
        sys.exit("the detector is not frozen in the registration (or the file changed): run `freeze` first")
    return Detector.load()


def cmd_score(a):
    det = _frozen()
    shard = _shard_of(a)
    out = _out("score_test", shard)
    done = {json.loads(l)["unit"] for l in out.read_text(encoding="utf-8").splitlines() if l.strip()} if out.exists() else set()
    todo = [u for u in _units("test", shard) if u["unit"] not in done]
    t0, n = time.time(), 0
    with out.open("a", encoding="utf-8") as f:
        for u in todo:
            if a.budget and (time.time() - t0) / 60 > a.budget:
                break
            rec, mixed = recipe_of(u)
            row = {"unit": u["unit"], "scene": u["scene"], "source": u["source"], "mixed": mixed,
                   "path": rec.get("path") if rec else None}
            if rec is None or rec.get("path") not in sc.FAMILIES:
                row["skipped"] = "no recipe" if rec is None else f"path {rec.get('path')} is not an open curve"
            else:
                truth = sc.candidate_of_recipe(rec)
                frs = [read_frame(s, h, u["primaries"], TEST_WIDTH) for s, h in u["frames"]]
                frs = [x for x in frs if x is not None]
                if not frs:
                    row["skipped"] = "unreadable"
                else:
                    feats = unit_features([c for c, _ in frs])
                    dec = det.decide(feats)
                    again = det.decide(unit_features([c.copy() for c, _ in frs]))
                    chosen = sc.parse_candidate(dec["candidate"])
                    per = defaultdict(list)
                    h1 = hashlib.sha256()
                    for codes, true in frs:
                        for name, c in (("chosen", chosen), ("shoulder", SHOULDER), ("truth", truth)):
                            pred = sc.invert(codes, c)
                            if name == "chosen":
                                h1.update(pred.tobytes())
                            r = score_pred(pred, codes, true)
                            if r is not None:
                                per[name].append(r)
                    h2 = hashlib.sha256()
                    for codes, _ in frs:
                        h2.update(sc.invert(codes, sc.parse_candidate(again["candidate"])).tobytes())
                    row.update({"truth": sc.candidate_id(truth), "curve": truth["curve"], "decision": dec,
                                "right": sc.detection_right(chosen, truth), "same_output": h1.digest() == h2.digest()
                                and again == dec, "frames": len(frs),
                                "scores": {k: {m: float(np.mean([x[m] for x in v])) for m in ("pu_-3ev", "pu_+3ev")}
                                           for k, v in per.items()}})
            f.write(json.dumps(row) + "\n")
            f.flush()
            n += 1
    left = len(todo) - n
    print(f"test: {n} units this run, " + ("all units scored" if left == 0 else f"{left} left: run again"), flush=True)
    return 0


def cmd_meridian(a):
    det = _frozen()
    items = [it for it in json.loads((REPO / "configs" / "compare_set_step10.json").read_text(encoding="utf-8"))["items"]
             if it["kind"] == "meridian"]
    by_shot = defaultdict(list)
    for it in items:
        by_shot[it["shot"]].append(it)
    out = _out("meridian", None)
    done = {json.loads(l)["unit"] for l in out.read_text(encoding="utf-8").splitlines() if l.strip()} if out.exists() else set()
    with out.open("a", encoding="utf-8") as f:
        for shot, its in sorted(by_shot.items()):
            if shot in done:
                continue
            frs = [read_frame(it["sdr_path"], it["hdr_path"], "2020", TEST_WIDTH) for it in its]
            frs = [x for x in frs if x is not None]
            row = {"unit": shot, "frames": len(frs)}
            if frs:
                dec = det.decide(unit_features([c for c, _ in frs]))
                ch = sc.parse_candidate(dec["candidate"])
                row["decision"] = dec
                row["per_frame"] = []
                for codes, true in frs:
                    rc, rs = score_pred(sc.invert(codes, ch), codes, true), score_pred(sc.invert(codes, SHOULDER), codes, true)
                    if rc and rs:
                        row["per_frame"].append({"chosen": rc, "shoulder": rs})
            f.write(json.dumps(row) + "\n")
            f.flush()
    print(f"Meridian: {len(by_shot)} shots scored")
    return 0


def cmd_flicker(a):
    det = _frozen()
    import step10_flicker as fl   # Meter and the frame reader of Step 10 (same T measure as the shot check)
    reg10 = json.loads((REPO / "configs" / "experiments" / "step10_time_aware_residual_1_5.json").read_text(encoding="utf-8"))
    frozen = {r["shot"]: r["sha256"] for r in reg10["baselines_measured"]["check_shots"]["shots"]}
    movies = sorted(p for p in Path(a.video).iterdir() if p.suffix.lower() in (".mov", ".mp4", ".mxf"))
    if {p.name for p in movies} != set(frozen):
        sys.exit(f"{a.video} does not hold the frozen check shots: {sorted(frozen)}")
    rows = []
    for mv in movies:
        if hashlib.sha256(mv.read_bytes()).hexdigest() != frozen[mv.name]:
            sys.exit(f"{mv.name} is not the frozen check shot (SHA-256 changed)")
        allf = list(fl.frames(mv, a.width))
        k = min(12, len(allf))
        pick = [allf[round(i * (len(allf) - 1) / max(k - 1, 1))].astype(np.float32) / 255.0 for i in range(k)]
        dec = det.decide(unit_features(pick))
        ch = sc.parse_candidate(dec["candidate"])
        meters = {"chosen": fl.Meter(), "shoulder": fl.Meter()}
        for fr in allf:
            codes = fr.astype(np.float32) / 255.0
            meters["chosen"].add(fr, sc.invert(codes, ch) @ s10.M709_2020.T)
            meters["shoulder"].add(fr, sc.invert(codes, SHOULDER) @ s10.M709_2020.T)
        row = {"shot": mv.name, "frames": len(allf), "decision": dec}
        for name, m in meters.items():
            p, n = m.p95()
            row[name] = {"t_p95_stops": p, "pixels": n, "pass": None if p is None else p <= fl.LIMIT}
        rows.append(row)
        print(json.dumps(row), flush=True)
    (OUT / "flicker.json").write_text(json.dumps(rows, indent=1), encoding="utf-8")
    return 0


def cmd_report(a):
    det = Detector.load()
    rows = [r for r in _read_jsonl("score_test*.jsonl") if "decision" in r]
    if not rows:
        sys.exit("score first")
    res = {"units": len(rows), "detector_sha256": _sha(MODEL)}
    per = defaultdict(list)
    for r in rows:
        per[r["curve"]].append(r["right"])
    acc = {k: float(np.mean(v)) for k, v in per.items()}
    gated = [acc[k] for k in sc.GATED_CURVES if k in acc]
    res["part1"] = {"per_curve": acc, "units_per_curve": {k: len(v) for k, v in per.items()},
                    "macro_gated": float(np.mean(gated)) if gated else None,
                    "missing_curves": [k for k in sc.GATED_CURVES if k not in acc]}
    res["part1"]["pass"] = bool(gated) and not res["part1"]["missing_curves"] and res["part1"]["macro_gated"] >= 0.85
    gated_rows = [r for r in rows if r["curve"] in sc.GATED_CURVES and "chosen" in r["scores"] and "shoulder" in r["scores"]]
    diffs = defaultdict(list)
    for r in gated_rows:
        diffs[r["scene"]].append(r["scores"]["chosen"]["pu_-3ev"] - r["scores"]["shoulder"]["pu_-3ev"])
    m, lo, hi = s10.cluster_bootstrap(diffs)
    res["part2"] = {"gain_db": m, "ci95": [lo, hi], "units": len(gated_rows), "scenes": len(diffs), "pass": lo > 0}
    rep = {}
    for k in ("pu_-3ev", "pu_+3ev"):
        for src in sorted({r["source"] for r in rows}):
            for ref in ("shoulder", "truth"):
                dd = defaultdict(list)
                for r in rows:
                    if r["source"] == src and "chosen" in r["scores"] and ref in r["scores"]:
                        dd[r["scene"]].append(r["scores"]["chosen"][k] - r["scores"][ref][k])
                if dd:
                    mm, l2_, h2 = s10.cluster_bootstrap(dd)
                    rep[f"{src}/{k}/chosen-{ref}"] = {"gain": mm, "ci95": [l2_, h2], "scenes": len(dd)}
    res["reported"] = rep
    mer = [json.loads(l) for l in (OUT / "meridian.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()] \
        if (OUT / "meridian.jsonl").is_file() else []
    res["part3"] = {"measured": bool(mer)}
    if mer:
        for k in ("pu_-3ev", "pu_+3ev"):
            dd = {r["unit"]: [x["chosen"][k] - x["shoulder"][k] for x in r.get("per_frame", [])] for r in mer}
            mm, l_, h_ = s10.cluster_bootstrap({s: v for s, v in dd.items() if v})
            res["part3"][k] = {"gain": mm, "ci95": [l_, h_], "pass": l_ > -0.1}
        res["part3"]["choices"] = dict(Counter(r["decision"]["candidate"] for r in mer if "decision" in r))
        res["part3"]["pass"] = all(res["part3"][k]["pass"] for k in ("pu_-3ev", "pu_+3ev"))
    fl = json.loads((OUT / "flicker.json").read_text(encoding="utf-8")) if (OUT / "flicker.json").is_file() else []
    res["part4"] = {"measured": bool(fl), "shots": [{"shot": r["shot"], "t_p95": r["chosen"]["t_p95_stops"],
                                                       "shoulder_t_p95": r["shoulder"]["t_p95_stops"],
                                                       "choice": r["decision"]["candidate"]} for r in fl]}
    if fl:
        res["part4"]["pass"] = all(r["chosen"]["pass"] is not False for r in fl)
    res["part5"] = {"units": len(rows), "same_output_all": all(r.get("same_output") for r in rows)}
    res["part5"]["pass"] = res["part5"]["same_output_all"]
    parts = [res["part1"]["pass"], res["part2"]["pass"], res["part3"].get("pass"), res["part4"].get("pass"), res["part5"]["pass"]]
    res["gate_pass"] = all(p is True for p in parts)
    res["fallback_share"] = float(np.mean([r["decision"]["fallback"] for r in rows]))
    L = ["# Step 16 gate scoring", "", f"Detector {res['detector_sha256'][:12]} (frozen), {len(rows)} test units.", "",
         "| part | result | passes |", "|---|---|---|",
         f"| (1) detection, macro over the registered curves | {res['part1']['macro_gated']:.3f} (>= 0.85)"
         + (f"; missing {res['part1']['missing_curves']}" if res['part1']['missing_curves'] else "") + f" | {'yes' if res['part1']['pass'] else 'no'} |",
         f"| (2) PU21 -3 EV gain over the shoulder, test pairs | {m:+.3f} dB, 95 % {lo:+.3f} to {hi:+.3f} ({len(diffs)} scenes) | {'yes' if res['part2']['pass'] else 'no'} |"]
    if mer:
        L.append(f"| (3) Meridian -3 / +3 EV against the shoulder | {res['part3']['pu_-3ev']['gain']:+.3f} "
                 f"[{res['part3']['pu_-3ev']['ci95'][0]:+.3f}] / {res['part3']['pu_+3ev']['gain']:+.3f} "
                 f"[{res['part3']['pu_+3ev']['ci95'][0]:+.3f}] (lower end > -0.1) | {'yes' if res['part3']['pass'] else 'no'} |")
    else:
        L.append("| (3) Meridian | not measured | no |")
    L.append(f"| (4) flicker, check shots | " + (", ".join(f"{s['shot']} {s['t_p95']:.3f}" if s['t_p95'] is not None else f"{s['shot']} —"
                                                       for s in res['part4']['shots']) if fl else "not measured")
             + f" | {'yes' if res['part4'].get('pass') else 'no'} |")
    L.append(f"| (5) same input, same output | {res['part5']['units']} units | {'yes' if res['part5']['pass'] else 'no'} |")
    L += ["", f"**Gate: {'passes' if res['gate_pass'] else 'does not pass'}.** Fallback to the shoulder on "
              f"{res['fallback_share']:.0%} of test units.", "", "| curve | test units | right |", "|---|---|---|"]
    L += [f"| {k} | {res['part1']['units_per_curve'][k]} | {v:.2f} |" for k, v in sorted(acc.items())]
    L += ["", "Reported, not gated (per source; chosen against the shoulder, and against each unit's own exact inverse):", "",
          "| source / measure | gain (dB) | 95 % interval | scenes |", "|---|---|---|---|"]
    L += [f"| {k} | {v['gain']:+.3f} | {v['ci95'][0]:+.3f} to {v['ci95'][1]:+.3f} | {v['scenes']} |" for k, v in rep.items()]
    (OUT / "gate.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    (OUT / "gate.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    print("\n".join(L))
    if a.write_registration:
        reg = json.loads(EXP.read_text(encoding="utf-8"))
        reg[f"result_{time.strftime('%Y_%m_%d')}"] = {"tool": "tools/step16_source_curve.py report", **res}
        EXP.write_text(json.dumps(reg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        print(f"written into {EXP.relative_to(REPO)}")
    return 0


def main(argv=None) -> int:
    global CORPUS
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--path-map", action="append", default=[])
    ap.add_argument("--corpus", default=CORPUS)
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("collect"); c.add_argument("--split", required=True); c.add_argument("--shard")
    c.add_argument("--budget", type=float, default=0.0, help="minutes"); c.add_argument("--per-source", type=int, default=0)
    sub.add_parser("fit"); sub.add_parser("freeze")
    s = sub.add_parser("score"); s.add_argument("--shard"); s.add_argument("--budget", type=float, default=0.0)
    sub.add_parser("meridian")
    fk = sub.add_parser("flicker"); fk.add_argument("--video", default="D:\\video"); fk.add_argument("--width", type=int, default=960)
    r = sub.add_parser("report"); r.add_argument("--write-registration", action="store_true")
    a = ap.parse_args(argv)
    MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    s10.MAPS[:] = MAPS
    CORPUS = a.corpus
    return {"collect": cmd_collect, "fit": cmd_fit, "freeze": cmd_freeze, "score": cmd_score, "meridian": cmd_meridian,
            "flicker": cmd_flicker, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
