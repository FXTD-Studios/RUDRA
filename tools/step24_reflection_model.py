#!/usr/bin/env python3
"""1.5 Step 24, fallback (c) (configs/experiments/step24_reflection_detector_1_5.json, amendment_2026_12_05_model): a
small U-Net that finds the visible reflection on glass from the SDR alone, trained on the glass composites.

    python tools/step24_reflection_model.py export --split train|val [--shard k/n] [--budget S]   CPU, resumes
    python tools/step24_reflection_model.py train  [--device cuda] [--minutes 60]                   GPU
    python tools/step24_reflection_model.py val    [--device cuda]          -> reports/step24/model_val.md / .json

Features per frame t (480x270, 12 channels): codes of t-1, t, t+1; the warp residual of log2 luminance from t-1 and
from t+1 (DIS medium); log2 of cue (b)'s floor-over-median ratio. Target: pane > 0.5 and S > 2 % of base.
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
import step24_reflection_detect as rd  # noqa: E402

FEAT = "G:\\datasets\\corpora\\rudra_reflection_composites_1_5\\features"
RUN = REPO / "runs" / "step24_reflection_1_5"
OUT = REPO / "reports" / "step24"
FW, FH = 480, 270
SEED = 20261205
NCH = 12


def _ratio(y: np.ndarray) -> np.ndarray:
    k = rd.P["ENV_PX"] | 1
    env = cv2.GaussianBlur(cv2.erode(y, np.ones((k, k), np.uint8)), (0, 0), k / 2)
    med = cv2.GaussianBlur(cv2.medianBlur(rd._u8(np.log2(y)), rd.P["MED_PX"] | 1).astype(np.float32), (0, 0), 3)
    med = np.exp2(np.interp(med, (0, 255), np.percentile(np.log2(y), [0.5, 99.5])))
    return np.log2(np.maximum(env, 1e-4) / np.maximum(med, 1e-4)).astype(np.float32)


def _resid(ly: np.ndarray, ly_other: np.ndarray) -> np.ndarray:
    """|log2 Y_t - log2 Y_other warped to t| with one dense flow (DIS medium) from t to other."""
    h, w = ly.shape
    f = rd.flow(rd._u8(ly), rd._u8(ly_other))
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    wp = cv2.remap(ly_other, xx + f[..., 0], yy + f[..., 1], cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
    return np.abs(ly - wp).astype(np.float32)


def features(frames8: list[np.ndarray]) -> np.ndarray:
    """(T-2, 12, FH, FW) float16 for the frames that have both neighbours; frames8 at any size (resized here)."""
    fr = [cv2.resize(f, (FW, FH), interpolation=cv2.INTER_AREA) for f in frames8]
    ys = [rd.lum(f) for f in fr]
    lys = [np.log2(y) for y in ys]
    out = []
    for t in range(1, len(fr) - 1):
        codes = np.concatenate([fr[t - 1], fr[t], fr[t + 1]], -1).astype(np.float32) / 255.0
        ch = [codes.transpose(2, 0, 1), _resid(lys[t], lys[t - 1])[None], _resid(lys[t], lys[t + 1])[None],
              _ratio(ys[t])[None]]
        out.append(np.concatenate(ch, 0))
    return np.stack(out).astype(np.float16)


def cmd_export(a) -> int:
    recipes = [json.loads(l) for l in (Path(gc.P(gc.OUT)) / "recipes.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
    todo = [r for r in recipes if r["split"] == a.split]
    k_, n_ = (int(v) for v in a.shard.split("/"))
    dst = Path(gc.P(FEAT)) / a.split
    dst.mkdir(parents=True, exist_ok=True)
    t0, done = time.time(), 0
    for i, r in enumerate(todo):
        if i % n_ != k_:
            continue
        out = dst / f"{r['id']}.npz"
        if out.exists():
            done += 1
            continue
        if a.budget and time.time() - t0 > a.budget:
            print(f"{done} done: run again", flush=True)
            return 3
        d = Path(gc.P(gc.OUT)) / r["split"] / r["id"]
        if (d / "done.json").exists():
            frames = [cv2.imread(str(p))[..., ::-1] for p in sorted(d.glob("sdr_*.png"))]
            L = gc.layers(r) if r["pane"] else None
        else:   # not rendered yet: make the SDR here (same function as the render stage)
            L = gc.layers(r)
            frames = [gc.to_sdr(L["base"][j] + L["spec"][j]) for j in range(L["base"].shape[0])]
        x = features(frames)
        if L is not None and r["pane"]:
            vis = (L["spec"].max(-1) > 0.02 * np.maximum(L["base"].max(-1), 1e-3)) & (L["matte"] > 0.5)[None]
        else:
            vis = np.zeros((len(frames), gc.HEIGHT, gc.WIDTH), bool)
        y = np.stack([cv2.resize(v.astype(np.uint8), (FW, FH), interpolation=cv2.INTER_NEAREST) for v in vis[1:-1]])
        tmp = out.with_suffix(".tmp.npz")
        np.savez_compressed(tmp, x=x, y=y.astype(np.uint8))
        tmp.replace(out)
        done += 1
    print(f"all {done} {a.split} clips exported (shard {a.shard})", flush=True)
    return 0


def make_net():
    import torch
    import torch.nn as nn

    def block(i, o):
        return nn.Sequential(nn.Conv2d(i, o, 3, padding=1), nn.GroupNorm(4, o), nn.SiLU(),
                             nn.Conv2d(o, o, 3, padding=1), nn.GroupNorm(4, o), nn.SiLU())

    class UNet(nn.Module):
        def __init__(self, c=(24, 48, 96)):
            super().__init__()
            self.e1, self.e2, self.e3 = block(NCH, c[0]), block(c[0], c[1]), block(c[1], c[2])
            self.pool = nn.MaxPool2d(2)
            self.u2 = nn.ConvTranspose2d(c[2], c[1], 2, stride=2)
            self.d2 = block(2 * c[1], c[1])
            self.u1 = nn.ConvTranspose2d(c[1], c[0], 2, stride=2)
            self.d1 = block(2 * c[0], c[0])
            self.head = nn.Conv2d(c[0], 1, 1)

        def forward(self, x):
            h, w = x.shape[-2:]
            ph, pw = (-h) % 4, (-w) % 4
            x = torch.nn.functional.pad(x, (0, pw, 0, ph), mode="replicate")
            e1 = self.e1(x)
            e2 = self.e2(self.pool(e1))
            e3 = self.e3(self.pool(e2))
            d2 = self.d2(torch.cat([self.u2(e3), e2], 1))
            d1 = self.d1(torch.cat([self.u1(d2), e1], 1))
            return self.head(d1)[..., :h, :w]

    return UNet()


def _norm(x):
    """Per-channel scaling fixed in advance (not fitted): codes are 0..1; residuals and the log ratio are stops."""
    import torch
    s = torch.ones(NCH, device=x.device)
    s[9:11] = 2.0          # residual stops: a few tenths typical
    s[11] = 0.5
    return x * s.view(1, NCH, 1, 1)


def cmd_train(a) -> int:
    import torch
    torch.manual_seed(SEED)
    rng = np.random.default_rng(SEED)
    files = sorted((Path(gc.P(FEAT)) / "train").glob("*.npz"))
    if len(files) < 300:
        sys.exit(f"only {len(files)} train clips exported: run export --split train first")
    X, Y = [], []
    for f in files:
        z = np.load(f)
        X.append(z["x"])
        Y.append(z["y"])
    X, Y = np.concatenate(X), np.concatenate(Y)              # (N, 12, FH, FW), (N, FH, FW)
    print(f"{len(files)} clips, {len(X)} frames, positive share {Y.mean():.3f}", flush=True)
    dev = a.device
    net = make_net().to(dev)
    print(f"{sum(p.numel() for p in net.parameters()) / 1e6:.3f} M weights", flush=True)
    opt = torch.optim.AdamW(net.parameters(), lr=1e-3, weight_decay=1e-4)
    steps, B, C = 15000, 16, 192
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, steps)
    scaler = torch.amp.GradScaler(enabled=dev.startswith("cuda"))
    t0 = time.time()
    RUN.mkdir(parents=True, exist_ok=True)
    for step in range(steps):
        idx = rng.integers(0, len(X), B)
        ys, xs = rng.integers(0, FH - C + 1, B), rng.integers(0, FW - C + 1, B)
        xb = np.stack([X[i][:, y:y + C, x:x + C] for i, y, x in zip(idx, ys, xs)]).astype(np.float32)
        yb = np.stack([Y[i][y:y + C, x:x + C] for i, y, x in zip(idx, ys, xs)]).astype(np.float32)
        if rng.random() < 0.5:
            xb, yb = xb[..., ::-1], yb[..., ::-1]
        xt = _norm(torch.from_numpy(np.ascontiguousarray(xb)).to(dev))
        yt = torch.from_numpy(np.ascontiguousarray(yb)).to(dev)[:, None]
        with torch.autocast(device_type="cuda" if dev.startswith("cuda") else "cpu", enabled=dev.startswith("cuda")):
            z = net(xt)
        z = z.float()
        p = torch.sigmoid(z)
        bce = torch.nn.functional.binary_cross_entropy_with_logits(z, yt)
        dice = 1 - (2 * (p * yt).sum() + 1) / (p.sum() + yt.sum() + 1)
        loss = bce + dice
        opt.zero_grad(set_to_none=True)
        scaler.scale(loss).backward()
        scaler.step(opt)
        scaler.update()
        sched.step()
        if step % 500 == 0:
            print(f"step {step} loss {loss.item():.4f} ({(time.time() - t0) / 60:.1f} min)", flush=True)
        if a.minutes and (time.time() - t0) / 60 > a.minutes:
            print(f"time limit at step {step}", flush=True)
            break
    torch.save({"model": net.state_dict(), "steps": step + 1, "seed": SEED}, RUN / "last.pt")
    print(f"saved {RUN / 'last.pt'} after {step + 1} steps", flush=True)
    return 0


def shot_probability(frames8: list[np.ndarray], net, dev) -> np.ndarray:
    """Mean over the shot of the per-frame probabilities, at FW x FH."""
    import torch
    x = torch.from_numpy(features(frames8).astype(np.float32)).to(dev)
    with torch.no_grad():
        p = torch.sigmoid(net(_norm(x)))[:, 0].mean(0).cpu().numpy()
    return p


def load_net(dev):
    import torch
    ck = torch.load(RUN / "last.pt", map_location=dev, weights_only=True)
    net = make_net().to(dev).eval()
    net.load_state_dict(ck["model"])
    return net


def region_of(prob: np.ndarray) -> np.ndarray:
    keep = (cv2.resize(prob, (gc.WIDTH, gc.HEIGHT), interpolation=cv2.INTER_LINEAR) >= 0.5).astype(np.float32)
    return np.clip(cv2.GaussianBlur(keep, (0, 0), gc.HEIGHT / 40.0) * 2.0, 0, 1)


def cmd_val(a) -> int:
    net = load_net(a.device)
    root = Path(gc.P(gc.OUT)) / "val"
    rows = []
    for d in sorted(x for x in root.iterdir() if (x / "done.json").exists()):
        frames = [cv2.imread(str(p))[..., ::-1] for p in sorted(d.glob("sdr_*.png"))]
        t = time.time()
        reg = region_of(shot_probability(frames, net, a.device))
        truth = cv2.imread(str(d / "pane.png"), cv2.IMREAD_GRAYSCALE) > 127
        det = reg > 0.5
        tp = float((det & truth).sum())
        rows.append({"clip": d.name, "pane": bool(truth.any()), "recall": tp / truth.sum() if truth.any() else None,
                     "precision": tp / det.sum() if det.any() else (None if not truth.any() else 0.0),
                     "area": float(reg.mean()), "secs": round(time.time() - t, 2)})
    pos = [r for r in rows if r["pane"]]
    neg = [r for r in rows if not r["pane"]]
    res = {"clips": len(rows), "recall": float(np.mean([r["recall"] for r in pos])),
           "precision": float(np.mean([r["precision"] or 0.0 for r in pos])),
           "neg_under_2pct": float(np.mean([r["area"] < 0.02 for r in neg])) if neg else None,
           "secs_per_clip": float(np.mean([r["secs"] for r in rows]))}
    res["val_targets_met"] = res["recall"] >= 0.6 and res["precision"] >= 0.6 and (res["neg_under_2pct"] or 0) >= 0.9
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "model_val.json").write_text(json.dumps({**res, "rows": rows}, indent=1))
    L = ["# Step 24 fallback (c): the small model on the composites' val split (scored once)", "",
         f"- recall {res['recall']:.3f}, precision {res['precision']:.3f} (targets 0.6 / 0.6)",
         f"- negatives under 2 % of the frame: {res['neg_under_2pct']} (target 0.9)",
         f"- {res['secs_per_clip']:.2f} s per 9-frame clip", "",
         f"**{'targets met' if res['val_targets_met'] else 'targets missed'}**"]
    (OUT / "model_val.md").write_text("\n".join(L) + "\n")
    print("\n".join(L))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("export", "train", "val"))
    ap.add_argument("--split", default="train", choices=("train", "val", "test"))
    ap.add_argument("--shard", default="0/1")
    ap.add_argument("--budget", type=float, default=0.0)
    ap.add_argument("--device", default="cpu")
    ap.add_argument("--minutes", type=float, default=60.0)
    ap.add_argument("--path-map", action="append", default=[])
    a = ap.parse_args(argv)
    gc.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    return {"export": cmd_export, "train": cmd_train, "val": cmd_val}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
