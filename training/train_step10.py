#!/usr/bin/env python3
"""1.5 Step 10: train the time-aware residual (training/step10_model.py) on the mix:v2 training split.

Registered before training: configs/experiments/step10_time_aware_residual_1_5.json. Losses (model_v1 in the
registration): PU21 on luminance at -3, 0 and +3 EV, over the pixels above the knee; frame to frame (F2F): on pixels
that hold still and sit above the knee, the change of the gain between the two centre frames must follow the truth's;
nothing below the knee changes (by construction, no loss needed). HDR-VDP and t-LPIPS are not in this first version
(no HDR-VDP in Python; t-LPIPS needs a network download): the registration records PU21 and F2F as their stand-ins.

    # smoke run (about 10 minutes on a GPU): proves the loop, the losses and the saving
    python training/train_step10.py --out runs/step10_smoke --steps 300 --batch 4 --val-every 100
    # full run (night): the amendment fixes steps, batch and lr before it starts
    python training/train_step10.py --out runs/step10_v1 --steps 60000 --batch 8 --budget-hours 10
    # resume: the same command; it continues from <out>/last.pt

GPU only when nothing else uses it (AGENTS.md). Writes <out>/log.jsonl, last.pt, best.pt (by validation PU21 gain
over the analytic route) and run.json (the arguments, the data counts, the registration's hash).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import random
import sys
import time
from pathlib import Path

import numpy as np
import torch
import torch.nn.functional as F

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from training.step10_common import KNEE, WINDOW  # noqa: E402
from training.step10_data import Step10Windows  # noqa: E402
from training.step10_model import Step10Net, analytic_shoulder, knee_weight, luminance  # noqa: E402

REG = REPO / "configs" / "experiments" / "step10_time_aware_residual_1_5.json"
_PU21 = (0.353487901, 0.3734658629, 8.277049286e-05, 0.9062562627, 0.09150303166, 0.9099517204, 596.3148142)
EVS = (-3.0, 0.0, 3.0)
STILL = 2.0 / 255.0


def pu21(y: torch.Tensor) -> torch.Tensor:
    p0, p1, p2, p3, p4, p5, p6 = _PU21
    yp = y.clamp(0.005, 10000.0).pow(p3)
    return p6 * (((p0 + p1 * yp) / (1.0 + p2 * yp)).pow(p4) - p5)


def pu_psnr(test: torch.Tensor, ref: torch.Tensor) -> torch.Tensor:
    mse = (pu21(test) - pu21(ref)).pow(2).flatten(1).mean(1).clamp_min(1e-12)
    peak = pu21(torch.tensor(10000.0))
    return 10.0 * torch.log10(peak * peak / mse)


class Stream(torch.utils.data.IterableDataset):
    """crops_per_read crops from each window read (amendment 2026-12-01); a worker's batch comes from its own stream, so
    its crops go through a shuffle buffer (4 windows deep) before they are handed out."""

    def __init__(self, root, maps, crop, seed, split="train", crops_per_read=1):
        self.args = (root, maps, crop, seed, split, crops_per_read)

    def __iter__(self):
        root, maps, crop, seed, split, k = self.args
        info = torch.utils.data.get_worker_info()
        if info is not None:   # one thread per worker: eight workers each spreading OpenCV over every core thrash
            import cv2
            cv2.setNumThreads(1)
            torch.set_num_threads(1)
        # training draws differ per worker and per (re)start; validation is the same set every time
        jitter = 1000 * (info.id if info else 0) + (int(time.time()) % 1000 if split == "train" else 0)
        ds = Step10Windows(root, maps, crop, seed + jitter, split)
        rng = random.Random(seed + jitter + 7)
        buf: list = []
        while True:
            # kept small while buffered: the codes as the exact 8-bit values they are (the truth stays float32: a sun in a
            # Poly Haven HDRI passes half float's 65,504); about 2.8 MB a crop, 0.35 GB a worker at 32 crops a read
            # Read only when the buffer runs low (1 Dec: it read a whole window for every crop handed out, so the
            # buffer grew by k - 1 crops a sample: the waits of 5-8 s a step and the workers' MemoryError)
            while len(buf) < (4 * k if k > 1 else 1):
                buf.extend(ds.draw_many(k, codes_u8=True))
            s = buf.pop(rng.randrange(len(buf))) if k > 1 else buf.pop()
            # the codes cross to the main process as the 8-bit values they are (a quarter of the bytes: on Windows the
            # workers hand batches over through shared memory); codes_float() makes them 0-1 on the GPU
            yield {"codes": torch.from_numpy(np.ascontiguousarray(s["codes"])).permute(0, 3, 1, 2).contiguous(),
                   "true": torch.from_numpy(s["true"]).permute(0, 3, 1, 2).contiguous(),
                   "moving": torch.tensor(float(s["moving"]))}


def codes_float(c: torch.Tensor) -> torch.Tensor:
    """8-bit codes (uint8) to 0-1 float32, exactly as u8 / 255 in NumPy; float input is passed through."""
    return c.float() / 255.0 if c.dtype == torch.uint8 else c


def losses(model, batch, device):
    codes = codes_float(batch["codes"].to(device, non_blocking=True))   # (B, WINDOW + 1, 3, H, W)
    true = batch["true"].to(device, non_blocking=True)              # (B, 2, 3, H, W), nits
    wa, wb = codes[:, :WINDOW], codes[:, 1:]
    ga, gb = model(wa), model(wb)
    ca, cb = wa[:, WINDOW // 2], wb[:, WINDOW // 2]
    out = {}
    pu = 0.0
    above = (knee_weight(ca) > 0).float()
    n_above = above.sum().clamp_min(1.0)
    pred_y = luminance(analytic_shoulder(ca)) * torch.exp2(ga)
    true_y = luminance(true[:, 0])
    for ev in EVS:
        k = 2.0 ** ev
        pu = pu + ((pu21(pred_y * k) - pu21(true_y * k)).abs() * above).sum() / n_above
    out["pu"] = pu / len(EVS)
    # F2F: where the source holds still above the knee, the gain changes as the truth does
    still = ((ca - cb).abs().amax(1, keepdim=True) <= STILL).float() * above * (knee_weight(cb) > 0).float()
    base_a, base_b = luminance(analytic_shoulder(ca)).clamp_min(1e-4), luminance(analytic_shoulder(cb)).clamp_min(1e-4)
    ra = torch.log2(true_y.clamp_min(1e-4) / base_a)
    rb = torch.log2(luminance(true[:, 1]).clamp_min(1e-4) / base_b)
    out["f2f"] = (((gb - ga) - (rb - ra)).abs() * still).sum() / still.sum().clamp_min(1.0)
    out["total"] = out["pu"] + 4.0 * out["f2f"]
    return out


@torch.no_grad()
def validate(model, val, device):
    model.eval()
    gains = []
    for b in val:
        codes = codes_float(b["codes"].to(device))
        wa = codes[:, :WINDOW]
        ca = wa[:, WINDOW // 2]
        base = luminance(analytic_shoulder(ca))
        pred = base * torch.exp2(model(wa))
        true = luminance(b["true"][:, 0].to(device))
        for ev in (-3.0, 3.0):
            k = 2.0 ** ev
            gains.append((pu_psnr(pred * k, true * k) - pu_psnr(base * k, true * k)).cpu())
    model.train()
    g = torch.cat(gains)
    return {"val_pu_gain_db": float(g.mean()), "val_pu_gain_median_db": float(g.median()), "val_n": int(g.numel())}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", default="G:/datasets/corpora/rudra_1_5_mix2")
    ap.add_argument("--path-map", action="append", default=[])
    ap.add_argument("--out", required=True)
    ap.add_argument("--steps", type=int, default=300)
    ap.add_argument("--batch", type=int, default=4)
    ap.add_argument("--crop", type=int, default=256)
    ap.add_argument("--lr", type=float, default=2e-4)
    ap.add_argument("--width", type=int, default=32)
    ap.add_argument("--workers", type=int, default=min(8, os.cpu_count() or 2))
    ap.add_argument("--val-every", type=int, default=500)
    ap.add_argument("--val-batches", type=int, default=16)
    ap.add_argument("--budget-hours", type=float, default=0.0)
    ap.add_argument("--device", default="cuda" if torch.cuda.is_available() else "cpu")
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--crops-per-read", type=int, default=4,
                    help="crops from each window of frames read (amendment 2026-12-01); validation always 1")
    a = ap.parse_args(argv)
    maps = [tuple(m.split("=", 1)) for m in a.path_map]
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    torch.manual_seed(a.seed); random.seed(a.seed); np.random.seed(a.seed)
    device = torch.device(a.device)
    model = Step10Net(width=a.width).to(device)
    opt = torch.optim.AdamW(model.parameters(), lr=a.lr, weight_decay=1e-4)
    step, best = 0, -math.inf
    last = out / "last.pt"
    if last.exists():
        ck = torch.load(last, map_location=device, weights_only=True)
        model.load_state_dict(ck["model"]); opt.load_state_dict(ck["opt"])
        step, best = int(ck["step"]), float(ck["best"])
        print(f"resumed at step {step}")
    counts = Step10Windows(a.root, maps, a.crop, a.seed).counts()
    (out / "run.json").write_text(json.dumps({
        "args": vars(a), "data": counts, "registration": str(REG.relative_to(REPO)),
        "registration_sha256": hashlib.sha256(REG.read_bytes()).hexdigest(), "torch": torch.__version__,
        "started": time.strftime("%Y-%m-%d %H:%M:%S")}, indent=1), encoding="utf-8")
    # NumPy's BLAS in the workers: one thread each (set before they start; they inherit the environment)
    for v in ("OMP_NUM_THREADS", "MKL_NUM_THREADS", "OPENBLAS_NUM_THREADS"):
        os.environ.setdefault(v, "1")
    loader = torch.utils.data.DataLoader(Stream(a.root, maps, a.crop, a.seed, crops_per_read=a.crops_per_read),
                                         batch_size=a.batch,
                                         num_workers=a.workers, pin_memory=device.type == "cuda",
                                         persistent_workers=a.workers > 0)
    vs = Stream(a.root, maps, a.crop, 12345, split="val")
    vit = iter(torch.utils.data.DataLoader(vs, batch_size=a.batch, num_workers=0))
    val = [next(vit) for _ in range(a.val_batches)]                 # one fixed validation set for the whole run
    sched = lambda s: a.lr * 0.5 * (1 + math.cos(math.pi * min(s, a.steps) / a.steps))
    t0 = time.time()
    log = (out / "log.jsonl").open("a", encoding="utf-8")
    amp = device.type == "cuda"
    # 1 Dec 2026: where a step's time goes: waiting for the loader, or the GPU's work (synchronised each step)
    t_last, wait_s, work_s, timed = time.time(), 0.0, 0.0, 0
    for batch in loader:
        t_got = time.time()
        wait_s += t_got - t_last
        if step >= a.steps or (a.budget_hours and time.time() - t0 > a.budget_hours * 3600):
            break
        for g in opt.param_groups:
            g["lr"] = sched(step)
        with torch.autocast(device.type, dtype=torch.bfloat16, enabled=amp):
            L = losses(model, batch, device)
        opt.zero_grad(set_to_none=True)
        L["total"].float().backward()
        torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
        opt.step()
        if amp:
            torch.cuda.synchronize()
        work_s += time.time() - t_got
        timed += 1
        step += 1
        if step % 20 == 0:
            rec = {"step": step, **{k: round(float(v), 5) for k, v in L.items()}, "lr": sched(step),
                   "s_per_step": round((time.time() - t0) / max(step, 1), 3),
                   "wait_s": round(wait_s / max(timed, 1), 3), "gpu_s": round(work_s / max(timed, 1), 3)}
            wait_s, work_s, timed = 0.0, 0.0, 0
            log.write(json.dumps(rec) + "\n"); log.flush()
            print(rec, flush=True)
        if step % a.val_every == 0 or step >= a.steps:
            v = validate(model, val, device)
            log.write(json.dumps({"step": step, **v}) + "\n"); log.flush()
            print({"step": step, **v}, flush=True)
            ck = {"model": model.state_dict(), "opt": opt.state_dict(), "step": step, "best": max(best, v["val_pu_gain_db"]),
                  "config": {"width": a.width, "window": WINDOW, "knee": KNEE}}
            torch.save(ck, last)
            if v["val_pu_gain_db"] > best:
                best = v["val_pu_gain_db"]
                torch.save({"model": model.state_dict(), "step": step, "val": v,
                            "config": {"width": a.width, "window": WINDOW, "knee": KNEE}}, out / "best.pt")
        t_last = time.time()   # validation and saving are not loader waiting
    log.close()
    print(f"stopped at step {step}; best validation PU21 gain over analytic {best:+.3f} dB")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
