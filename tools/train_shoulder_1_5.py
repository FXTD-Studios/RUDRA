#!/usr/bin/env python3
"""1.5 Step 9: the learned shoulder -- one (knee, stops) per shot, read from the SDR alone.

Registered in configs/experiments/step9_learned_shoulder_1_5.json; baselines in reports/step9_baselines_1_5.md
(tools/step9_baselines.py). Same decode, exposure fit and scoring as the baselines, so the numbers compare.

How it learns (numpy only, CPU, no torch):

  1. `features`  For every shot (train, val and test): features of its SDR codes (how much of the frame sits near
                 white, the shape of the top of the histogram, clipped areas, colour of the brights) and its COST
                 TABLE: for each candidate shoulder on a grid (knee 125..235 by 5, stops 0..6 by 0.25), the shot's
                 PU21-PSNR at -3 and +3 EV against its HDR truth. Cached as JSON lines, resumable, --part k/n so
                 two workers can share the work.
  2. `fit`       Ridge regression from the features to the whole cost table (each candidate's score relative to the
                 fixed shoulder), alpha picked on val. At run time: predict the table, take its best candidate; if
                 no candidate is predicted to beat the fixed shoulder by --margin dB, keep the fixed one.
  3. `eval`      Scores the chosen shoulder per held-out shot exactly as tools/step9_baselines.py does and writes
                 the report: plain / fixed / learned / oracle, per split and per SDR path, against the gate
                 (beat fixed on test at -3 and +3 EV; nothing changed below code 140, under 0.01 stop).

Only knees whose shoulder is < 0.01 stop at code 140 are candidates, so "nothing below the knee changes" holds by
construction. One answer per shot keeps the shoulder itself constant inside a shot; the registered flicker gate
(T-gate p95 on the rendered output) is NOT measured by this tool (PR #109 review), so its verdict covers the PU21
and code-140 parts only.

    python tools/train_shoulder_1_5.py features <manifests...> --cache reports/step9_shoulder_cache.jsonl --path-map G:\\datasets=/mnt/g/datasets
    python tools/train_shoulder_1_5.py fit --cache reports/step9_shoulder_cache.jsonl --model configs/models/shoulder_1_5.json
    python tools/train_shoulder_1_5.py eval <held-out manifests...> --cache reports/step9_shoulder_cache.jsonl --model configs/models/shoulder_1_5.json --report reports/step9_shoulder_1_5.md
"""
from __future__ import annotations

import argparse
import json
import sys
import time
import zlib
from collections import defaultdict
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
for p in (REPO, REPO / "tools"):
    if str(p) not in sys.path:
        sys.path.insert(0, str(p))

import step9_baselines as b9  # noqa: E402

SEL = b9.SEL                                    # 140: the code the gate protects below
MAX_BELOW = 0.01                                # stops allowed at code 140
KNEES = np.arange(125.0, 236.0, 5.0)
STOPS = np.arange(0.0, 6.01, 0.25)


def candidates() -> np.ndarray:
    """(knee, stops) pairs whose shoulder stays under MAX_BELOW stop at code 140."""
    out = []
    for k in KNEES:
        for s in STOPS:
            if float(b9.shoulder(np.array(SEL / 255.0), k, s)) < MAX_BELOW:
                out.append((float(k), float(s)))
    return np.array(out, np.float64)


CANDS = candidates()
FIXED_I = int(np.argmin(np.abs(CANDS[:, 0] - b9.FIXED[0]) + np.abs(CANDS[:, 1] - b9.FIXED[1])))
PLAIN_I = int(np.argmin(CANDS[:, 1] * 1000 + np.abs(CANDS[:, 0] - 235)))   # stops 0: no shoulder

# ---------------------------------------------------------------------------------------------- features
THRESH = (140, 165, 190, 210, 230, 245, 250, 254)
HIST_EDGES = np.linspace(128, 256, 17)


def shot_features(frames) -> np.ndarray:
    """From the SDR only: what a player sees before it lifts anything."""
    f = []
    m = np.concatenate([fr["m"].ravel() for fr in frames]) * 255.0
    sat = np.concatenate([fr["sat"].ravel() for fr in frames])
    allc = np.concatenate([fr["allclip"].ravel() for fr in frames])
    n = max(m.size, 1)
    for t in THRESH:
        f.append(float((m >= t).sum()) / n)
    h, _ = np.histogram(m, bins=HIST_EDGES)
    f += list(h / n)
    top = m >= 230
    f.append(float(sat[top].mean()) if top.any() else 0.0)
    clip = m >= 250
    f.append(float(allc[clip].mean()) if clip.any() else 0.0)
    f += [float(np.median(m)) / 255.0, float(m.mean()) / 255.0, float(np.percentile(m, 99)) / 255.0,
          float(np.percentile(m, 99.9)) / 255.0]
    f.append(float(np.mean([fr["blob"] for fr in frames])))
    f.append(float(np.mean([fr["edge"] for fr in frames])))
    near = f[0]
    f.append(float(np.log10(near + 1e-4)))
    f.append(float(np.log10(f[6] + 1e-5)))      # >= 250
    return np.array(f, np.float64)


def read_frame(row, maps):
    sdr = cv2.imread(b9.remap(row["sdr"], maps), cv2.IMREAD_COLOR)
    hdr = cv2.imread(b9.remap(row["hdr"], maps), cv2.IMREAD_UNCHANGED)
    if sdr is None or hdr is None:
        return None
    h, w = sdr.shape[:2]
    size = (b9.WIDTH, max(1, round(h * b9.WIDTH / w)))
    codes = cv2.resize(sdr[..., ::-1].astype(np.float32) / 255.0, size, interpolation=cv2.INTER_AREA)
    lin = b9.decode_hdr_u16(hdr[..., ::-1], b9.storage_for(row["root"])).astype(np.float32)
    lin = cv2.resize(lin, size, interpolation=cv2.INTER_AREA)
    root = str(row["root"]).lower()
    wt = b9.W2020 if ("fxtd" in root or "netflix" in root) else b9.W709   # FXTD and Netflix HDR are stored in BT.2020
    ytrue = (lin @ wt) * 203.0
    y = (np.power(codes, 2.4) @ b9.W709) * 100.0
    m = codes.max(axis=-1)
    mn = codes.min(axis=-1)
    sat = np.where(m > 0, (m - mn) / np.maximum(m, 1e-6), 0.0)
    allclip = codes.min(axis=-1) >= 250 / 255.0
    full8 = sdr.max(axis=-1) >= 250
    blob = 0.0
    if full8.any():
        nlab, _, stats, _ = cv2.connectedComponentsWithStats(full8.astype(np.uint8), connectivity=4)
        blob = float(stats[1:, cv2.CC_STAT_AREA].max()) / full8.size if nlab > 1 else 0.0
    # how sharp the edge into white is: mean code step at the border of the >= 230 area
    top = (m >= 230 / 255.0).astype(np.uint8)
    ring = (cv2.dilate(top, np.ones((3, 3), np.uint8)) > 0) & (top == 0)
    edge = float(m[ring].mean()) if ring.any() else 0.0
    return {"m": m, "y": y, "yt": ytrue, "sat": sat, "allclip": allclip, "blob": blob, "edge": edge}


def cost_table(frames, rng) -> tuple[dict, float] | tuple[None, None]:
    """PU21-PSNR at -3 / +3 EV of every candidate, per shot, the way step9_baselines scores (frames concatenated)."""
    m = np.concatenate([f["m"].ravel() for f in frames])
    y = np.concatenate([f["y"].ravel() for f in frames])
    yt = np.concatenate([f["yt"].ravel() for f in frames])
    mid = (m >= b9.MID[0] / 255.0) & (m <= b9.MID[1] / 255.0) & (y > 0) & (yt > 0)
    if mid.sum() < 50:
        return None, None
    s = float(np.median(np.log2(yt[mid])) - np.median(np.log2(y[mid])))
    base = y * 2 ** s
    n = m.size
    kmin = CANDS[:, 0].min() / 255.0
    aff = np.flatnonzero(m > kmin)
    rest = np.ones(n, bool)
    rest[aff] = False
    take = aff if aff.size <= 20000 else rng.choice(aff, 20000, replace=False)
    scale = aff.size / max(take.size, 1)
    peak = float(b9.pu21(np.array(b9._PU21_MAX)))
    out = {}
    for ev in b9.EVS:
        g = 2 ** ev
        const = float(np.sum((b9.pu21(base[rest] * g) - b9.pu21(yt[rest] * g)) ** 2))
        bt, mt, tt = base[take], m[take], b9.pu21(yt[take] * g)
        lift = np.stack([b9.shoulder(mt, k, st) for k, st in CANDS])            # (C, P)
        err = np.sum((b9.pu21(bt[None] * g * 2 ** lift) - tt[None]) ** 2, axis=1) * scale
        mse = (const + err) / n
        out[f"{ev:+.0f}"] = (10.0 * np.log10(peak * peak / np.maximum(mse, 1e-30))).round(4).tolist()
    return out, s


def load_rows(manifests, splits, maps):
    """step9_baselines' rows, with each row's root set to its pairs directory (the folder holding sdr/, hdr/ and
    _ingest_config.json), so a manifest kept outside its pairs directory still finds its storage block."""
    rows = []
    for mf in manifests:
        for r in b9.load_rows([mf], splits):
            root = Path(b9.remap(r["sdr"], maps).replace("\\", "/")).parent.parent
            r["root"] = root
            r["set"] = root.name[:-2] if root.name.endswith("_b") else root.name
            rows.append(r)
    return rows


def cmd_features(a) -> int:
    maps = [tuple(m.split("=", 1)) for m in a.path_map]
    rows = load_rows(a.manifests, {"train", "val", "test"}, maps)
    curve = sdr_curves(a.manifests, maps)
    by_shot = defaultdict(list)
    for r in rows:
        by_shot[(r["split"], r["scene"], r["set"])].append(r)
    cache = Path(a.cache)
    done = set()
    if cache.is_file():
        for line in cache.read_text(encoding="utf-8").splitlines():
            if line.strip():
                e = json.loads(line)
                if e.get("features") is not None and e.get("pu"):   # a failed read is tried again (PR #109 review)
                    done.add((e["split"], e["scene"], e["set"]))
    k, nparts = (int(x) for x in a.part.split("/"))
    todo = [key for key in sorted(by_shot) if key not in done and zlib.crc32(key[1].encode()) % nparts == k - 1]
    print(f"{len(by_shot)} shots, {len(done)} cached, {len(todo)} to do in part {a.part}", flush=True)
    t0 = time.time()
    wrote = 0
    with cache.open("a", encoding="utf-8") as out:
        for key in todo:
            if a.budget and time.time() - t0 > a.budget:
                break
            rs = sorted(by_shot[key], key=lambda r: r["sdr"])
            kf = min(a.frames_per_shot, len(rs))
            picks = [rs[round(i * (len(rs) - 1) / max(kf - 1, 1))] for i in range(kf)]
            frames = [f for f in (read_frame(r, maps) for r in picks) if f is not None]
            entry = {"split": key[0], "scene": key[1], "set": key[2], "frames": len(frames),
                     "curve": curve_of(picks[0]["sdr"], curve, maps)}
            if frames:
                rng = np.random.default_rng(zlib.crc32(key[1].encode()))
                table, s = cost_table(frames, rng)
                if table is not None:
                    entry.update(features=shot_features(frames).round(6).tolist(), exposure=round(s, 4), pu=table)
            out.write(json.dumps(entry) + "\n")
            out.flush()
            wrote += 1
    print(f"wrote {wrote} in {time.time() - t0:.0f} s; left {len(todo) - wrote}", flush=True)
    return 0


def sdr_curves(manifests, maps) -> dict:
    """sdr path -> its SDR render's curve (the manifests' sdr_curve, or the moves' meta block), for the per-path table."""
    out = {}
    for mf in manifests:
        for line in Path(mf).read_text(encoding="utf-8").splitlines():
            if not line.strip():
                continue
            r = json.loads(line)
            if "sdr_frames" in r:
                c = r.get("sdr_curve") or (r.get("sdr_render") or {}).get("curve", "")
                for p in r["sdr_frames"]:
                    out[p] = c
            else:
                out[r["sdr_path"]] = r.get("sdr_curve", "")
    return out


def curve_of(sdr: str, curve: dict, maps) -> str:
    """The SDR path that made this frame: the manifest's sdr_curve, else the frame's meta JSON (camera moves)."""
    c = curve.get(sdr, "")
    if c:
        return c
    p = b9.remap(sdr, maps)
    for a, b in (("/sdr/", "/meta/"), ("\\sdr\\", "\\meta\\")):
        if a in p:
            mp = Path(p.replace(a, b)).with_suffix(".json")
            try:
                r = json.loads(mp.read_text(encoding="utf-8")).get("sdr_render", {})
                return r.get("path") or r.get("curve") or ""
            except (OSError, ValueError):
                return ""
    return ""


# ---------------------------------------------------------------------------------------------- fit / predict
def load_cache(path):
    shots = []
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        if line.strip():
            e = json.loads(line)
            if e.get("features") is not None and e.get("pu"):   # the same test `features` uses for done (PR #109 review)
                shots.append(e)
    return shots


def objective(e) -> np.ndarray:
    """Per candidate: mean PU21-PSNR over -3 / +3 EV (higher is better)."""
    return 0.5 * (np.array(e["pu"]["-3"]) + np.array(e["pu"]["+3"]))


def design(shots, mean=None, std=None):
    X = np.array([s["features"] for s in shots], np.float64)
    if mean is None:
        mean, std = X.mean(0), X.std(0) + 1e-9
    Xs = (X - mean) / std
    return np.hstack([Xs, np.ones((len(shots), 1))]), mean, std


def predict_choice(model, feats: np.ndarray) -> tuple[int, float]:
    x = (np.asarray(feats, np.float64) - np.array(model["mean"])) / np.array(model["std"])
    x = np.append(x, 1.0)
    gain = x @ np.array(model["W"])                      # predicted dB over the fixed shoulder, per candidate
    i = int(np.argmax(gain))
    if gain[i] < model["margin_db"]:
        return model["fixed_index"], 0.0
    return i, float(gain[i])


def ridge(X, Y, alpha):
    d = X.shape[1]
    reg = alpha * np.eye(d)
    reg[-1, -1] = 0.0                                    # no penalty on the bias
    return np.linalg.solve(X.T @ X + reg, X.T @ Y)


def chosen_score(model, shots):
    """Mean PU21-PSNR (both EVs, from the cached tables) of the model's choices vs the fixed shoulder."""
    got, fixed = [], []
    for s in shots:
        i, _ = predict_choice(model, s["features"])
        obj = objective(s)
        got.append(obj[i])
        fixed.append(obj[FIXED_I])
    return float(np.mean(got)), float(np.mean(fixed))


def cmd_fit(a) -> int:
    shots = load_cache(a.cache)
    train = [s for s in shots if s["split"] == "train"]
    val = [s for s in shots if s["split"] == "val"]
    if not train or not val:
        raise SystemExit("the cache needs train and val shots")
    X, mean, std = design(train)
    Y = np.stack([objective(s) - objective(s)[FIXED_I] for s in train])
    Y = np.clip(Y, -a.clip_db, a.clip_db)                 # a few shots with huge swings must not steer the fit
    best = None
    for alpha in a.alphas:
        W = ridge(X, Y, alpha * len(train))
        for margin in a.margins:
            model = {"mean": mean.tolist(), "std": std.tolist(), "W": W.tolist(), "margin_db": margin,
                     "fixed_index": FIXED_I}
            sc, fx = chosen_score(model, val)
            print(f"alpha {alpha:g} margin {margin:g}: val {sc:.3f} dB (fixed {fx:.3f})", flush=True)
            if best is None or sc > best[0]:
                best = (sc, alpha, margin, W)
    sc, alpha, margin, W = best
    model = {
        "name": "rudra_shoulder_1_5", "version": 1,
        "what": "ridge regression: SDR features of a shot -> predicted PU21-PSNR gain over the fixed shoulder "
                "(knee 165, +2 stops) for each candidate (knee, stops); pick the best, keep the fixed one unless "
                "the best is predicted to win by margin_db",
        "features": FEATURE_NAMES, "candidates": CANDS.tolist(), "fixed_index": FIXED_I,
        "mean": mean.tolist(), "std": std.tolist(), "W": W.tolist(), "alpha": alpha, "margin_db": margin,
        "trained_on": {"shots": len(train), "sets": sorted({s["set"] for s in train})},
        "val_mean_pu_db": sc,
    }
    Path(a.model).parent.mkdir(parents=True, exist_ok=True)
    Path(a.model).write_text(json.dumps(model), encoding="utf-8")
    print(f"chose alpha {alpha:g}, margin {margin:g} dB: val {sc:.3f} dB; wrote {a.model}")
    return 0


FEATURE_NAMES = ([f"share_ge_{t}" for t in THRESH] + [f"hist_{int(HIST_EDGES[i])}_{int(HIST_EDGES[i + 1])}" for i in range(16)]
                 + ["sat_ge_230", "allclip_share_of_ge_250", "median", "mean", "p99", "p999", "largest_clip_blob",
                    "ring_code_around_ge_230", "log_share_ge_140", "log_share_ge_250"])


# ---------------------------------------------------------------------------------------------- eval
def cmd_eval(a) -> int:
    model = json.loads(Path(a.model).read_text(encoding="utf-8"))
    cands = np.array(model["candidates"])
    shots = {(s["split"], s["scene"], s["set"]): s for s in load_cache(a.cache)}
    maps = [tuple(m.split("=", 1)) for m in a.path_map]
    rows = load_rows(a.manifests, set(a.splits.split(",")), maps)
    curve = sdr_curves(a.manifests, maps)
    by_shot = defaultdict(list)
    for r in rows:
        by_shot[(r["split"], r["scene"], r["set"])].append(r)
    per = defaultdict(lambda: defaultdict(list))
    by_curve = defaultdict(lambda: defaultdict(list))
    by_set = defaultdict(lambda: defaultdict(list))
    picks_log, n = [], defaultdict(int)
    below_max = 0.0
    for key, rs in sorted(by_shot.items()):
        rs = sorted(rs, key=lambda r: r["sdr"])
        kf = min(a.frames_per_shot, len(rs))
        picks = [rs[round(i * (len(rs) - 1) / max(kf - 1, 1))] for i in range(kf)]
        frames = [f for f in (read_frame(r, maps) for r in picks) if f is not None]
        if not frames:
            continue
        m = np.concatenate([f["m"].ravel() for f in frames])
        y = np.concatenate([f["y"].ravel() for f in frames])
        yt = np.concatenate([f["yt"].ravel() for f in frames])
        mid = (m >= b9.MID[0] / 255.0) & (m <= b9.MID[1] / 255.0) & (y > 0) & (yt > 0)
        if mid.sum() < 50:
            continue
        s = float(np.median(np.log2(yt[mid])) - np.median(np.log2(y[mid])))
        base = y * 2 ** s
        feats = shot_features(frames)
        i, gain = predict_choice(model, feats)
        knee, stops = cands[i]
        lifted = b9.shoulder(m, knee, stops)
        below = m < SEL / 255.0
        if below.any():
            below_max = max(below_max, float(lifted[below].max()))
        res = {"plain": base, "fixed": base * 2 ** b9.shoulder(m, *b9.FIXED), "learned": base * 2 ** lifted}
        c = shots.get(key)
        if c is not None:     # oracle on the same candidate grid, from the cached table
            j = int(np.argmax(objective(c)))
            res["oracle"] = base * 2 ** b9.shoulder(m, *cands[j])
        cv = curve_of(picks[0]["sdr"], curve, maps) or "?"
        for name, pred in res.items():
            for kk, v in b9.score(pred, yt, m).items():
                per[name][(key[0], kk)].append(v)
                by_curve[(name, key[0], cv)][kk].append(v)
                by_set[(name, key[0], key[2])][kk].append(v)
        picks_log.append({"shot": key[1], "split": key[0], "set": key[2], "curve": cv, "knee": knee, "stops": stops,
                          "predicted_gain_db": round(gain, 3)})
        n[key[0]] += 1
    summ = {name: {f"{sp}/{kk}": float(np.nanmean(v)) for (sp, kk), v in d.items()} for name, d in per.items()}
    t = summ["learned"]
    f = summ["fixed"]
    has_test = n.get("test", 0) > 0
    ok_ev = has_test and all(t.get(f"test/pu_{ev:+.0f}ev", -1) > f.get(f"test/pu_{ev:+.0f}ev", 0) for ev in b9.EVS)
    # paired, per shot: how often the learned shoulder beats the fixed one, and a bootstrap 95 % interval of the mean gain
    paired = []
    rng = np.random.default_rng(0)
    for sp in sorted(n):
        for ev in b9.EVS:
            kk = f"pu_{ev:+.0f}ev"
            d = np.array(per["learned"][(sp, kk)]) - np.array(per["fixed"][(sp, kk)])
            boots = [float(np.mean(rng.choice(d, d.size))) for _ in range(2000)]
            paired.append(f"| {sp} | {ev:+.0f} EV | {d.mean():+.2f} | {np.percentile(boots, 2.5):+.2f} .. "
                          f"{np.percentile(boots, 97.5):+.2f} | {int((d > 0.005).sum())} / {int((d < -0.005).sum())} / {d.size} |")
    ok_below = below_max < MAX_BELOW
    L = ["# Step 9: learned shoulder (1.5)", "",
         (f"**PU21 and code-140 parts of the gate: {'PASS' if ok_ev and ok_below else 'NOT MET'}** — beats fixed on "
          f"test at -3 and +3 EV: {'yes' if ok_ev else 'no'}; " if has_test else "**Gate: not judged** (no test shots in this run); ") +
         f"largest change below code 140: {below_max:.4f} stop (limit {MAX_BELOW}); "
         "flicker: NOT MEASURED here (the shoulder is constant per shot, but the registered gate measures the rendered "
         "output's T-gate p95), so this is not a full-gate pass.", "",
         f"Model: {Path(a.model).name} (alpha {model['alpha']:g}, margin {model['margin_db']:g} dB, "
         f"trained on {model['trained_on']['shots']} shots of {', '.join(model['trained_on']['sets'])}).",
         "Held-out shots: " + ", ".join(f"{k} {v}" for k, v in sorted(n.items())), "",
         "| method | split | PU21-PSNR -3 EV (dB) | PU21-PSNR +3 EV (dB) | error above code 140 (stops) |",
         "|---|---|---|---|---|"]
    for name in ("plain", "fixed", "learned", "oracle"):
        d = summ.get(name, {})
        for sp in sorted({k.split("/")[0] for k in d}):
            L.append(f"| {name} | {sp} | {d.get(f'{sp}/pu_-3ev', float('nan')):.2f} | {d.get(f'{sp}/pu_+3ev', float('nan')):.2f} "
                     f"| {d.get(f'{sp}/stops_above_140', float('nan')):.3f} |")
    L += ["", "## Learned minus fixed, per shot", "", "| split | EV | mean gain (dB) | 95 % interval (bootstrap) | better / worse / shots |",
          "|---|---|---|---|---|", *paired]
    L += ["", "## Per held-out set", "", "| set | split | shots | fixed -3 / +3 | learned -3 / +3 | oracle -3 / +3 |", "|---|---|---|---|---|---|"]
    for (name, sp, st) in sorted(k for k in by_set if k[0] == "fixed"):
        fx, ln, orc = by_set[("fixed", sp, st)], by_set[("learned", sp, st)], by_set.get(("oracle", sp, st))
        o = f"{np.mean(orc['pu_-3ev']):.2f} / {np.mean(orc['pu_+3ev']):.2f}" if orc else "-"
        L.append(f"| {st} | {sp} | {len(fx['pu_-3ev'])} | {np.mean(fx['pu_-3ev']):.2f} / {np.mean(fx['pu_+3ev']):.2f} | "
                 f"{np.mean(ln['pu_-3ev']):.2f} / {np.mean(ln['pu_+3ev']):.2f} | {o} |")
    L += ["", "## Per SDR path (test)", "", "| path | shots | fixed -3 / +3 | learned -3 / +3 |", "|---|---|---|---|"]
    for cv in sorted({k[2] for k in by_curve if k[1] == "test"}):
        fx, ln = by_curve.get(("fixed", "test", cv)), by_curve.get(("learned", "test", cv))
        if not fx:
            continue
        L.append(f"| {cv} | {len(fx['pu_-3ev'])} | {np.mean(fx['pu_-3ev']):.2f} / {np.mean(fx['pu_+3ev']):.2f} | "
                 f"{np.mean(ln['pu_-3ev']):.2f} / {np.mean(ln['pu_+3ev']):.2f} |")
    kept = sum(1 for p in picks_log if p["predicted_gain_db"] == 0.0)
    L += ["", f"Choices: kept the fixed shoulder on {kept} of {len(picks_log)} shots; "
          f"median knee {np.median([p['knee'] for p in picks_log]):.0f}, median stops {np.median([p['stops'] for p in picks_log]):.2f}."]
    text = "\n".join(L) + "\n"
    print(text)
    if a.report:
        Path(a.report).write_text(text, encoding="utf-8")
    if a.json:
        Path(a.json).write_text(json.dumps({"summary": summ, "shots": dict(n), "below_max": below_max,
                                            "pu21_code140_pass": ok_ev and ok_below, "flicker": "not measured",
                                            "picks": picks_log}, indent=1),
                                encoding="utf-8")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("features")
    p.add_argument("manifests", nargs="+")
    p.add_argument("--cache", required=True)
    p.add_argument("--path-map", action="append", default=[])
    p.add_argument("--frames-per-shot", type=int, default=3)
    p.add_argument("--part", default="1/1")
    p.add_argument("--budget", type=float, default=0.0, help="stop after this many seconds (resumable)")
    p = sub.add_parser("fit")
    p.add_argument("--cache", required=True)
    p.add_argument("--model", required=True)
    p.add_argument("--alphas", type=float, nargs="+", default=[0.01, 0.1, 1.0, 10.0, 100.0])
    p.add_argument("--margins", type=float, nargs="+", default=[0.0, 0.1, 0.25, 0.5])
    p.add_argument("--clip-db", type=float, default=6.0)
    p = sub.add_parser("eval")
    p.add_argument("manifests", nargs="+")
    p.add_argument("--model", required=True)
    p.add_argument("--cache", required=True, help="for the oracle column")
    p.add_argument("--splits", default="val,test")
    p.add_argument("--path-map", action="append", default=[])
    p.add_argument("--frames-per-shot", type=int, default=3)
    p.add_argument("--report")
    p.add_argument("--json")
    a = ap.parse_args(argv)
    return {"features": cmd_features, "fit": cmd_fit, "eval": cmd_eval}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
