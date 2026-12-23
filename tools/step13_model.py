#!/usr/bin/env python3
"""1.5 Step 13, the small model (configs/experiments/step13_light_surface_1_5.json, amendment_2026_12_04_model).

The rules missed on val (study_2026_12_04), so, as the registration's method.model allows, a small network looks at a
low-resolution picture around each near-white area (and the area's own features) and predicts the gain in stops the
1.5 shoulder should get there, from -1 to +2. The gain map is feathered in space and faded in from code 165, so below
the knee the master is the shoulder's exactly; over time it follows its previous value where the picture holds still.

    python tools/step13_model.py export --split train|val [--per-source 300] [--shard i/n]    # CPU, resumable
    python tools/step13_model.py train [--device cuda] [--minutes 90]                          # GPU
    python tools/step13_model.py val                                                           # the trigger, CPU
    python tools/step13_model.py gate [--shard i/n]                                            # Meridian + moves, CPU
    python tools/step13_model.py flicker --video D:\\video                                     # check shots, CPU
    python tools/step13_model.py report                                                        # reports/step13/gate.md

Development data only for export, train and val (tools/step13_study.py's rows: train and val splits, never Meridian
or the moves test). gate and flicker run only after val passes (or with --after-val-fail, reported only).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
import time
from collections import defaultdict
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))
import step9_baselines as b9  # noqa: E402
import step10_baselines as s10  # noqa: E402
import step13_study as st  # noqa: E402

EXP = REPO / "configs" / "experiments" / "step13_light_surface_1_5.json"
OUT = REPO / "reports" / "step13"
WORK = Path(os.environ.get("RUDRA_STEP13_WORK", "G:/rudra_training/step13_1_5"))   # the exported areas (big)
RUN = Path(os.environ.get("RUDRA_STEP13_RUN", str(REPO / "runs" / "step13_model")))
NEAR_WHITE, KNEE, MIN_AREA = 230, 165, 4
CROP = 48                         # the low-resolution picture around an area, CROP x CROP
G_LO, G_HI = -1.0, 2.0            # the registration's steer range, stops
FEATHER = 4.0                     # Gaussian sigma of the gain map, px at 960 wide
EMA = 0.8                         # over time: weight of the previous gain where the picture holds still
STILL = 2                         # codes
NFEAT = 8
SEED = 20261204
VAL_DB, BOOT_SEED, GATE_SEED = 0.3, 20261204, 20261202


# ---- areas, features, crops (the SDR alone) -------------------------------------------------------------------

def areas(codes: np.ndarray):
    """codes: HxWx3 float 0..1 (960 wide). The near-white areas: (labels, list of (index, feats[8], crop[5,CROP,CROP]))."""
    m8 = np.rint(codes * 255.0).max(-1)
    nw = (m8 >= NEAR_WHITE).astype(np.uint8)
    n, lab, stats, _ = cv2.connectedComponentsWithStats(nw, connectivity=8)
    H, W = nw.shape
    disp = st.luma_codes(codes)
    mx, mn = codes.max(-1), codes.min(-1)
    sat = np.where(mx > 1e-4, (mx - mn) / np.maximum(mx, 1e-4), 0.0)
    k3 = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (3, 3))
    k13 = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (13, 13))
    k33 = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (33, 33))
    out = []
    side_max = max(H, W)                              # the context is at most the frame's size
    P = side_max // 2 + 2                             # padding for the context squares (zeros outside the frame)
    base = cv2.copyMakeBorder(np.dstack([codes, nw.astype(np.float32)]).astype(np.float32), P, P, P, P,
                              cv2.BORDER_CONSTANT, value=0)
    labp = cv2.copyMakeBorder(lab.astype(np.int32), P, P, P, P, cv2.BORDER_CONSTANT, value=0)
    for i in range(1, n):
        x, y, w, h, area = (int(v) for v in stats[i])
        if area < MIN_AREA:
            continue
        x0, y0, x1, y1 = max(0, x - 20), max(0, y - 20), min(W, x + w + 20), min(H, y + h + 20)
        reg = (lab[y0:y1, x0:x1] == i).astype(np.uint8)
        r1 = cv2.dilate(reg, k13) & ~cv2.dilate(reg, k3) & 1
        r2 = cv2.dilate(reg, k33) & ~cv2.dilate(reg, k13) & 1
        sel = reg.astype(bool)
        D = disp[y0:y1, x0:x1]
        reg_l = float(np.median(D[sel]))
        l1 = float(np.median(D[r1.astype(bool)])) if r1.any() else reg_l
        l2 = float(np.median(D[r2.astype(bool)])) if r2.any() else l1
        feats = np.array([
            np.log10(max(area / (H * W), 1e-7)),
            float((m8[y0:y1, x0:x1][sel] >= 250).mean()),
            float(np.log2(max(reg_l, 1e-5) / max(l1, 1e-5))),
            float(np.log2(max(l1, 1e-5) / max(l2, 1e-5))),
            float(sat[y0:y1, x0:x1][sel].mean()),
            (float(m8[y0:y1, x0:x1][sel].mean()) - 240.0) / 10.0,
            float(area / max(1, w * h)),
            float(x == 0 or y == 0 or x + w == W or y + h == H),
        ], np.float32)
        # the context: a square around the area, three times its size (at least 48 px), as CROP x CROP
        side = min(side_max, max(48, 3 * max(w, h)))
        cx, cy = x + w / 2.0, y + h / 2.0
        sx0, sy0 = int(round(cx - side / 2)) + P, int(round(cy - side / 2)) + P
        win = base[sy0:sy0 + side, sx0:sx0 + side]                       # R, G, B, near-white
        mwin = (labp[sy0:sy0 + side, sx0:sx0 + side] == i).astype(np.float32)
        crop = np.empty((5, CROP, CROP), np.float32)
        small = cv2.resize(win, (CROP, CROP), interpolation=cv2.INTER_AREA)
        crop[0:3] = small[..., 0:3].transpose(2, 0, 1)
        crop[3] = cv2.resize(mwin, (CROP, CROP), interpolation=cv2.INTER_AREA)
        crop[4] = small[..., 3]
        out.append((i, feats, crop))
    return lab, out


def gain_map(lab: np.ndarray, gains: dict, codes: np.ndarray) -> np.ndarray:
    """Per-pixel steer in stops: each area's gain, feathered in space, faded in from code 165 to 230 (0 at and below
    165, so the shoulder's own picture there)."""
    G = np.zeros(lab.shape, np.float32)
    M = np.zeros(lab.shape, np.float32)
    if gains:
        idx = np.zeros(int(lab.max()) + 1, np.float32)
        has = np.zeros_like(idx)
        for i, g in gains.items():
            idx[i] = g
            has[i] = 1.0
        G, M = idx[lab], has[lab]
        G = cv2.GaussianBlur(G * M, (0, 0), FEATHER)
        M = cv2.GaussianBlur(M, (0, 0), FEATHER)
        G = np.where(M > 1e-3, G / np.maximum(M, 1e-3), 0.0) * np.clip(M * 4.0, 0.0, 1.0)
    m8 = np.rint(codes * 255.0).max(-1)
    t = np.clip((m8 - KNEE) / (NEAR_WHITE - KNEE), 0.0, 1.0)
    fade = t * t * (3.0 - 2.0 * t)
    return (G * fade).astype(np.float32)


def steer(shoulder_rgb: np.ndarray, gmap: np.ndarray) -> np.ndarray:
    return shoulder_rgb * np.exp2(gmap)[..., None]


class Temporal:
    """Over time, the gain map follows its previous value where the picture holds still (no channel moves more than 2
    codes), starting again where it moves."""

    def __init__(self, ema: float = EMA):
        self.ema, self.prev = ema, None

    def __call__(self, codes8: np.ndarray, g: np.ndarray) -> np.ndarray:
        if self.prev is not None:
            pc, pg = self.prev
            still = np.abs(codes8.astype(np.int16) - pc.astype(np.int16)).max(-1) <= STILL
            g = np.where(still, self.ema * pg + (1.0 - self.ema) * g, g).astype(np.float32)
        self.prev = (codes8, g)
        return g


# ---- the network -----------------------------------------------------------------------------------------------

def make_net():
    import torch
    from torch import nn

    class Step13Net(nn.Module):
        """About 30 k weights: small enough for the app to run it on the CPU for every area of a frame."""

        def __init__(self):
            super().__init__()
            self.conv = nn.Sequential(
                nn.Conv2d(5, 16, 3, stride=2, padding=1), nn.ReLU(),     # 24
                nn.Conv2d(16, 32, 3, stride=2, padding=1), nn.ReLU(),    # 12
                nn.Conv2d(32, 48, 3, stride=2, padding=1), nn.ReLU(),    # 6
                nn.AdaptiveAvgPool2d(1), nn.Flatten())
            self.head = nn.Sequential(nn.Linear(48 + NFEAT, 64), nn.ReLU(), nn.Linear(64, 1))

        def forward(self, crop, feats):
            z = self.head(torch.cat([self.conv(crop), feats], 1))[:, 0]
            # -1 .. +2 stops, 0 (the shoulder as it is) at z = 0
            return torch.where(z >= 0, G_HI * torch.tanh(z / G_HI), -G_LO * torch.tanh(z / -G_LO))

    return Step13Net()


_NET = {}


def predict(items, device="cpu") -> dict:
    """items: areas()'s list. {area index: gain in stops}."""
    if not items:
        return {}
    import torch
    if "net" not in _NET:
        ck = torch.load(RUN / "best.pt", map_location=device, weights_only=True)
        net = make_net().to(device).eval()
        net.load_state_dict(ck["model"])
        _NET["net"], _NET["norm"] = net, ck["norm"]
    mu, sd = (np.asarray(v, np.float32) for v in _NET["norm"])
    crops = torch.from_numpy(np.stack([c for _, _, c in items])).to(device)
    feats = torch.from_numpy((np.stack([f for _, f, _ in items]) - mu) / sd).to(device)
    with torch.no_grad():
        g = _NET["net"](crops, feats).float().cpu().numpy()
    return {i: float(v) for (i, _, _), v in zip(items, g)}


def steered(codes: np.ndarray, device="cpu"):
    """The 1.5 shoulder (BT.2020 nits) and the steered master, with the gain map."""
    sh = s10.analytic(codes, True)
    lab, items = areas(codes)
    g = gain_map(lab, predict(items, device), codes)
    return sh, steer(sh, g), g


# ---- export (CPU) ----------------------------------------------------------------------------------------------

def _shard(s):
    i, n = (int(v) for v in s.split("/"))
    return i, n


def _id(asset) -> str:
    return hashlib.sha1(str(asset).encode()).hexdigest()[:16]


def cmd_export(a):
    i_sh, n_sh = _shard(a.shard)
    out = WORK / "areas" / a.split
    out.mkdir(parents=True, exist_ok=True)
    todo = []
    for src in st.SOURCES:
        rows = [r for r in st.rows_of(src) if r["split"] == a.split]
        todo += rows[:a.per_source if a.split == "train" else a.per_source // 3]
    todo = [r for k, r in enumerate(todo) if k % n_sh == i_sh]
    t0, done = time.time(), 0
    for r in todo:
        f = out / f"{_id(r['asset_id'])}.npz"
        if f.exists():
            continue
        if a.budget and (time.time() - t0) / 60 > a.budget:
            print(f"left: run again ({done} this run)", flush=True)
            return
        p = st.read_pair(r)
        if p is None:
            np.savez_compressed(f, skipped=np.array(1))
            continue
        codes, true = p
        sy, ty = s10.analytic(codes, True) @ b9.W2020, true @ b9.W2020
        k = s10.fit(sy, ty, codes.max(-1))
        if k is None:
            np.savez_compressed(f, skipped=np.array(1))
            continue
        lab, items = areas(codes)
        d = np.log2(np.maximum(ty, 1e-4)) - np.log2(np.maximum(k * sy, 1e-4))
        tg = np.array([float(np.median(d[lab == i])) for i, _, _ in items], np.float32)
        px = np.array([int((lab == i).sum()) for i, _, _ in items], np.float32)
        extra = {}
        if a.split == "val":   # the val score reads the frame again from here, not from G:\datasets
            extra = {"codes8": np.rint(codes * 255).astype(np.uint8), "ty": ty.astype(np.float16), "k": np.array(k)}
        np.savez_compressed(f, asset=np.array(str(r["asset_id"])), source=np.array(r["source"]),
                            scene=np.array(str(r.get("scene_id") or r["asset_id"])),
                            feats=np.stack([x for _, x, _ in items]) if items else np.zeros((0, NFEAT), np.float32),
                            crops=(np.stack([c for _, _, c in items]) * 255).astype(np.uint8) if items else np.zeros((0, 5, CROP, CROP), np.uint8),
                            target=tg, px=px, **extra)
        done += 1
    print(f"all {len(todo)} pairs of this shard done", flush=True)


def _load(split):
    F, C, T, P = [], [], [], []
    for f in sorted((WORK / "areas" / split).glob("*.npz")):
        z = np.load(f)
        if "skipped" in z or len(z["target"]) == 0:
            continue
        F.append(z["feats"]); C.append(z["crops"]); T.append(z["target"]); P.append(z["px"])
    return np.concatenate(F), np.concatenate(C), np.concatenate(T), np.concatenate(P)


# ---- train (GPU) -----------------------------------------------------------------------------------------------

def cmd_train(a):
    import torch
    torch.manual_seed(SEED)
    np.random.seed(SEED)
    Ft, Ct, Tt, Pt = _load("train")
    Fv, Cv, Tv, Pv = _load("val")
    mu, sd = Ft.mean(0), Ft.std(0) + 1e-6
    dev = a.device
    def tens(F, C, T, P):
        return (torch.from_numpy(C).to(dev), torch.from_numpy((F - mu) / sd).float().to(dev),
                torch.from_numpy(np.clip(T, G_LO, G_HI)).to(dev), torch.from_numpy(np.sqrt(P)).to(dev))
    tr, va = tens(Ft, Ct, Tt, Pt), tens(Fv, Cv, Tv, Pv)
    net = make_net().to(dev)
    opt = torch.optim.AdamW(net.parameters(), lr=2e-3, weight_decay=1e-4)
    def loss_of(batch, train):
        c, f, t, w = batch
        g = net(c.float() / 255.0, f)
        return (w * (g - t) ** 2).sum() / w.sum()
    def val_loss():
        net.eval()
        with torch.no_grad():
            tot = wsum = 0.0
            for s in range(0, len(va[0]), 4096):
                b = tuple(x[s:s + 4096] for x in va)
                g = net(b[0].float() / 255.0, b[1])
                tot += float((b[3] * (g - b[2]) ** 2).sum()); wsum += float(b[3].sum())
        net.train()
        return tot / wsum
    zero = float((va[3] * va[2] ** 2).sum() / va[3].sum())
    RUN.mkdir(parents=True, exist_ok=True)
    log = (RUN / "train.jsonl").open("a")
    best, t0, step, n = float("inf"), time.time(), 0, len(tr[0])
    print(f"{n} train areas, {len(va[0])} val areas; val loss of no steer {zero:.4f}", flush=True)
    while (time.time() - t0) / 60 < a.minutes and step < a.steps:
        idx = torch.randint(0, n, (256,), device=dev)
        l = loss_of(tuple(x[idx] for x in tr), True)
        opt.zero_grad(); l.backward(); opt.step()
        step += 1
        if step % 500 == 0:
            v = val_loss()
            rec = {"step": step, "train": l.item(), "val": v, "val_no_steer": zero, "minutes": (time.time() - t0) / 60}
            log.write(json.dumps(rec) + "\n"); log.flush()
            if v < best:
                best = v
                torch.save({"model": net.state_dict(), "norm": [mu.tolist(), sd.tolist()], "step": step, "val": v,
                            "val_no_steer": zero}, RUN / "best.pt")
            print(json.dumps(rec), flush=True)
    print(f"best val {best:.4f} (no steer {zero:.4f}) -> {RUN / 'best.pt'}", flush=True)


# ---- scoring -----------------------------------------------------------------------------------------------------

def near_white_pu(pred_y, true_y, codes, ev=-3.0, min_px=200):
    m8 = np.rint(codes * 255.0).max(-1)
    sel = m8 >= NEAR_WHITE
    if sel.sum() < min_px:
        return None
    return b9.pu_psnr(pred_y[sel] * 2 ** ev, true_y[sel] * 2 ** ev)


def surface_err(pred_y, true_y, codes, k):
    """Median |log2 error| on near-white pixels whose truth is at most 1 stop over the SDR white's level (k x 203)."""
    m8 = np.rint(codes * 255.0).max(-1)
    sel = (m8 >= NEAR_WHITE) & (true_y > 0) & (true_y <= 2.0 * k * 203.0) & (pred_y > 0)
    if sel.sum() < 50:
        return None
    return float(np.median(np.abs(np.log2(pred_y[sel]) - np.log2(true_y[sel]))))


def cmd_val(a):
    diffs, rows = defaultdict(list), []
    for f in sorted((WORK / "areas" / "val").glob("*.npz")):
        z = np.load(f)
        if "skipped" in z or "codes8" not in z:
            continue
        codes = z["codes8"].astype(np.float32) / 255.0
        ty, k = z["ty"].astype(np.float32), float(z["k"])
        sh, st_, _ = steered(codes, a.device)
        a_ = near_white_pu(k * (sh @ b9.W2020), ty, codes)
        b_ = near_white_pu(k * (st_ @ b9.W2020), ty, codes)
        if a_ is None or b_ is None or not (np.isfinite(a_) and np.isfinite(b_)):
            continue
        diffs[str(z["scene"])].append(b_ - a_)
        rows.append({"asset": str(z["asset"]), "source": str(z["source"]), "shoulder": a_, "steered": b_})
    m, lo, hi = s10.cluster_bootstrap(diffs, seed=BOOT_SEED)
    res = {"frames": len(rows), "scenes": len(diffs), "gain_db": round(m, 4), "ci95": [round(lo, 4), round(hi, 4)],
           "trigger": f"gain >= {VAL_DB} dB and the interval above 0", "pass": bool(m >= VAL_DB and lo > 0),
           "by_source": {s: round(float(np.mean([r["steered"] - r["shoulder"] for r in rows if r["source"] == s])), 4)
                         for s in sorted({r["source"] for r in rows})}}
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "val.json").write_text(json.dumps(res, indent=2), encoding="utf-8")
    print(json.dumps(res, indent=2))


def _val_passed(a) -> bool:
    v = OUT / "val.json"
    if v.exists() and json.loads(v.read_text(encoding="utf-8")).get("pass"):
        return True
    if a.after_val_fail:
        print("val did not pass: scoring anyway, reported only (--after-val-fail)")
        return True
    sys.exit("val did not pass (reports/step13/val.json): the gate is not run; the step closes with the fixed shoulder")


def cmd_gate(a):
    _val_passed(a)
    i_sh, n_sh = _shard(a.shard)
    cache = OUT / f"gate_{i_sh}.jsonl"
    done = {json.loads(l)["asset_id"] for l in cache.read_text().splitlines() if l.strip()} if cache.exists() else set()
    its = [it for k, it in enumerate(s10.items()) if k % n_sh == i_sh]
    with cache.open("a") as fo:
        for it in its:
            if it["asset_id"] in done:
                continue
            r = s10.read(it)
            if r is None:
                fo.write(json.dumps({"asset_id": it["asset_id"], "error": "unreadable"}) + "\n")
                continue
            codes, true = r
            ty, m = true @ b9.W2020, codes.max(-1)
            sh, stp, g = steered(codes, a.device)
            k = s10.fit(sh @ b9.W2020, ty, m)                 # one fit for both: the steer leaves the mid-tones alone
            rec = {"asset_id": it["asset_id"], "kind": it["kind"], "shot": it["shot"]}
            below = np.rint(codes * 255).max(-1) <= KNEE
            rec["below_knee_equal"] = bool(np.array_equal(sh[below], stp[below]))
            rec["steered_px_share"] = float((np.abs(g) > 1e-4).mean())
            if k is None:
                rec["skipped"] = "too few mid-tones"
            else:
                for name, p in (("shoulder", sh), ("steered", stp)):
                    py = k * (p @ b9.W2020)
                    rec[name] = {"pu_-3ev_nw": near_white_pu(py, ty, codes, -3.0),
                                 "pu_0ev_nw": near_white_pu(py, ty, codes, 0.0),
                                 "pu_+3ev_nw": near_white_pu(py, ty, codes, 3.0),
                                 "surface_med_stops": surface_err(py, ty, codes, k)}
            fo.write(json.dumps(rec) + "\n"); fo.flush()
    print(f"gate shard {i_sh}/{n_sh}: {len(its)} frames done", flush=True)


def cmd_flicker(a):
    _val_passed(a)
    import step10_flicker as fl
    reg10 = json.loads((REPO / "configs" / "experiments" / "step10_time_aware_residual_1_5.json").read_text(encoding="utf-8"))
    frozen = {r["shot"]: r["sha256"] for r in reg10["baselines_measured"]["check_shots"]["shots"]}
    shots = []
    movies = [Path(a.video) / s for s in sorted(frozen)] + ([Path(a.v02)] if a.v02 else [])
    for mv in movies:
        if not mv.exists():
            shots.append({"shot": mv.name, "missing": True}); continue
        if mv.name in frozen and hashlib.sha256(mv.read_bytes()).hexdigest() != frozen[mv.name]:
            sys.exit(f"{mv} is not the frozen check shot")
        m_today, m_steer, tmp = fl.Meter(), fl.Meter(), Temporal()
        n = 0
        for f8 in fl.frames(mv, 960):
            codes = f8.astype(np.float32) / 255.0
            sh = s10.analytic(codes, True)
            lab, items = areas(codes)
            g = tmp(f8, gain_map(lab, predict(items, a.device), codes))
            m_today.add(f8, sh)
            m_steer.add(f8, steer(sh, g))
            n += 1
        (t0, _), (t1, n1) = m_today.p95(), m_steer.p95()
        shots.append({"shot": mv.name, "frames": n, "t_today": t0, "t_steered": t1, "pixels": n1,
                      "pass": t1 is None or t1 <= 0.10})
        print(json.dumps(shots[-1]), flush=True)
    (OUT / "flicker.json").write_text(json.dumps(shots, indent=2), encoding="utf-8")


def cmd_report(a):
    rows = {}
    for f in sorted(OUT.glob("gate_*.jsonl")):
        for l in f.read_text().splitlines():
            if l.strip():
                e = json.loads(l); rows[e["asset_id"]] = e
    res = {"frames": len(rows)}
    for kind in ("meridian", "moves"):
        for key in ("pu_-3ev_nw", "pu_0ev_nw", "pu_+3ev_nw", "surface_med_stops"):
            diffs = defaultdict(list)
            for e in rows.values():
                if e.get("kind") != kind or "shoulder" not in e:
                    continue
                a_, b_ = e["shoulder"].get(key), e["steered"].get(key)
                if a_ is not None and b_ is not None and np.isfinite(a_) and np.isfinite(b_):
                    diffs[e["shot"]].append(b_ - a_)
            if diffs:
                m, lo, hi = s10.cluster_bootstrap(diffs, seed=GATE_SEED)
                res[f"{kind}/{key}"] = {"diff": round(m, 4), "ci95": [round(lo, 4), round(hi, 4)],
                                        "frames": sum(len(v) for v in diffs.values()), "shots": len(diffs)}
    p1 = res.get("meridian/pu_-3ev_nw", {})
    p2 = res.get("meridian/surface_med_stops", {})
    p3 = all(e.get("below_knee_equal", True) for e in rows.values())
    fl_ = json.loads((OUT / "flicker.json").read_text()) if (OUT / "flicker.json").exists() else None
    res["parts"] = {"1_pu_-3ev_near_white": bool(p1) and p1["ci95"][0] > 0,
                    "2_surfaces": bool(p2) and p2["ci95"][1] < 0.05,
                    "3_below_knee_equal": p3,
                    "4_flicker": None if fl_ is None else all(s.get("pass", False) for s in fl_ if not s.get("missing"))}
    res["pass"] = all(v is True for v in res["parts"].values())
    (OUT / "gate.json").write_text(json.dumps({"gate": res, "flicker": fl_}, indent=2), encoding="utf-8")
    L = ["# Step 13 gate (the small model)", "", f"Frames scored: {res['frames']}", "",
         "| measure | steered minus shoulder | 95 % (by shot) | frames / shots |", "|---|---|---|---|"]
    for k, v in res.items():
        if isinstance(v, dict) and "diff" in v:
            L.append(f"| {k} | {v['diff']:+.4f} | [{v['ci95'][0]:+.4f}, {v['ci95'][1]:+.4f}] | {v['frames']} / {v['shots']} |")
    L += ["", "Parts: " + ", ".join(f"{k} {'pass' if v else ('not measured' if v is None else 'FAIL')}"
                                    for k, v in res["parts"].items()), "", f"**Gate: {'PASS' if res['pass'] else 'FAIL'}**"]
    if fl_:
        L += ["", "| shot | T p95 today | T p95 steered |", "|---|---|---|"]
        L += [f"| {s['shot']} | {s.get('t_today')} | {s.get('t_steered')} |" for s in fl_]
    (OUT / "gate.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("export", "train", "val", "gate", "flicker", "report"))
    ap.add_argument("--split", default="train", choices=("train", "val"))
    ap.add_argument("--per-source", type=int, default=300)
    ap.add_argument("--shard", default="0/1")
    ap.add_argument("--budget", type=float, default=0.0, help="minutes (export)")
    ap.add_argument("--device", default="cpu")
    ap.add_argument("--minutes", type=float, default=90.0)
    ap.add_argument("--steps", type=int, default=200000)
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--v02", default="D:\\v02\\04.mp4")
    ap.add_argument("--after-val-fail", action="store_true")
    ap.add_argument("--path-map", action="append", default=[])
    a = ap.parse_args(argv)
    st.MAPS[:] = s10.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    {"export": cmd_export, "train": cmd_train, "val": cmd_val, "gate": cmd_gate, "flicker": cmd_flicker,
     "report": cmd_report}[a.cmd](a)
    return 0


if __name__ == "__main__":
    sys.exit(main())
