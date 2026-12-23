"""Step 25 (1.5): train the compression model on build_data.py's crops. Registered:
configs/experiments/step25_compression_model_1_5.json.

Each step: a batch of 128 x 128 crops (aligned to 16 px inside the 256 crops, so the codec's grid stays aligned), five
frames each, flipped and reversed in time at random. Loss (Charbonnier) against the master's 10-bit codes: luma, the
4:2:0 chroma at half weight, and the luma the way +3 stops shows it (the error times 8^(1/2.4) where the master is below
display 0.42, as tools/compression_eval/metrics.lift does) at half weight. AdamW, the learning rate on a cosine over the
time budget, bf16 on the GPU. Every --select-every steps the select crops (scenes kept out of training) are scored and
best.pt is the checkpoint with the largest mean gain there (luma at +0 and at +3, in dB over the encode).

v3 (configs/experiments/step25_v3_compression_model_1_5.json): --channels/--blocks set the model's size (saved in
every checkpoint as "arch"); --detail and --temporal turn on the v3 loss terms. With either on, each sample is six
frames and the model cleans two consecutive centre frames: the temporal term is Charbonnier on the frame-to-frame
change of the output against the master's (luma), the detail term on the 8 x 8 block means of |y - blur(y)| (sigma
1.5), output against master. Every select scoring also scores --train-probe fixed training crops ("train" in the log).

  python tools/compression_model/train.py --data G:/rudra_training/ccm_1_5 --out runs/step25_v1 --hours 5
Re-running resumes from <out>/last.pt.
"""
from __future__ import annotations

import argparse
import json
import math
import os
import sys
import time

import numpy as np
import torch
import torch.nn.functional as F

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from model import FRAMES, Net, apply  # noqa: E402

PATCH = 128
LIFT = 8.0 ** (1 / 2.4)   # metrics.lift's slope below display 0.42
KNEE = 0.42


def load(data: str, role: str, ram_gb: float = 16.0) -> dict:
    """The role's arrays: read into memory when they fit in ram_gb (random crops from a disk are slow), else mapped."""
    paths = {k: os.path.join(data, f"{role}_{k}.npy") for k in ("in_y", "in_uv", "tg_y", "tg_uv")}
    size = sum(os.path.getsize(p) for p in paths.values()) / 2 ** 30
    return {k: np.load(p, mmap_mode=None if size <= ram_gb else "r") for k, p in paths.items()}


def batch(d: dict, rng: np.random.Generator, n: int, device: str, select: bool = False, index: int = 0, frames: int = FRAMES):
    """(input y, input uv, target y, target uv) in 8-bit code units / 255. frames = FRAMES: one target, the centre
    frame's. frames = FRAMES + 1: targets (B, 2, ...) for the centres of frames 0-4 and 1-5."""
    two = frames == FRAMES + 1
    N, Fr = d["in_y"].shape[:2]
    if select:
        idx = np.arange(index, min(index + n, N))
        starts = np.full(len(idx), (Fr - FRAMES) // 2)
        oy = ox = np.zeros(len(idx), int)
        size = d["in_y"].shape[2]
    else:
        idx = np.sort(rng.integers(0, N, n))
        starts = rng.integers(0, Fr - frames + 1, n)
        size = PATCH
        oy = rng.integers(0, (d["in_y"].shape[2] - PATCH) // 16 + 1, n) * 16
        ox = rng.integers(0, (d["in_y"].shape[3] - PATCH) // 16 + 1, n) * 16
    iy, iuv, ty, tuv = [], [], [], []
    for k, i in enumerate(idx):
        s, y0, x0 = starts[k], oy[k], ox[k]
        c = s + FRAMES // 2
        cs = slice(c, c + 2) if two else c
        a = np.asarray(d["in_y"][i, s:s + frames, y0:y0 + size, x0:x0 + size], np.float32)
        b = np.asarray(d["in_uv"][i, s:s + frames, :, y0 // 2:(y0 + size) // 2, x0 // 2:(x0 + size) // 2], np.float32)
        t = np.asarray(d["tg_y"][i, cs, y0:y0 + size, x0:x0 + size], np.float32) / 4.0
        u = np.asarray(d["tg_uv"][i, cs, :, y0 // 2:(y0 + size) // 2, x0 // 2:(x0 + size) // 2], np.float32) / 4.0
        if not select:
            if rng.random() < 0.5:
                a, b, t, u = a[..., ::-1], b[..., ::-1], t[..., ::-1], u[..., ::-1]
            if rng.random() < 0.5:
                a, b, t, u = a[..., ::-1, :], b[..., ::-1, :], t[..., ::-1, :], u[..., ::-1, :]
            if rng.random() < 0.5:   # time reversed: with two targets, the two centres swap
                a, b = a[::-1], b[::-1]
                if two:
                    t, u = t[::-1], u[::-1]
        iy.append(np.ascontiguousarray(a)); iuv.append(np.ascontiguousarray(b))
        ty.append(np.ascontiguousarray(t)); tuv.append(np.ascontiguousarray(u))
    to = lambda x: torch.from_numpy(np.stack(x)).to(device, non_blocking=True) / 255.0
    return to(iy), to(iuv), to(ty), to(tuv)


def charb(x: torch.Tensor) -> torch.Tensor:
    return torch.sqrt(x * x + 1e-6).mean()


def loss_of(py, puv, ty, tuv):
    disp = (ty * 255.0 - 16.0) / 219.0
    dark = (disp < KNEE).float()
    return charb(py - ty) + 0.5 * charb(puv - tuv) + 0.5 * charb((py - ty) * LIFT * dark)


def blur(x: torch.Tensor, sigma: float = 1.5) -> torch.Tensor:
    """Gaussian blur of (B, H, W), reflect padding (cv2.GaussianBlur's default border, as metrics.hf)."""
    r = int(3 * sigma + 0.5)
    k = torch.exp(-torch.arange(-r, r + 1, device=x.device, dtype=x.dtype) ** 2 / (2 * sigma * sigma))
    k = k / k.sum()
    x = F.pad(x.unsqueeze(1), (r, r, r, r), mode="reflect")
    x = F.conv2d(x, k.view(1, 1, 1, -1))
    return F.conv2d(x, k.view(1, 1, -1, 1)).squeeze(1)


def detail_energy(y: torch.Tensor) -> torch.Tensor:
    """8 x 8 block means of |y - blur(y)|: the local texture energy metrics.py's detail measure counts."""
    return F.avg_pool2d((y - blur(y)).abs().unsqueeze(1), 8).squeeze(1)


def psnr(a: torch.Tensor, b: torch.Tensor) -> torch.Tensor:   # on display 0..1, per sample
    da = ((a * 255.0 - 16.0) / 219.0).clamp(0, 1)
    db = ((b * 255.0 - 16.0) / 219.0).clamp(0, 1)
    m = ((da - db) ** 2).flatten(1).mean(1).clamp_min(1e-12)
    return -10 * torch.log10(m)


def lifted(a: torch.Tensor) -> torch.Tensor:
    d = ((a * 255.0 - 16.0) / 219.0).clamp(0, 1)
    return (torch.clamp(d ** 2.4 * 8.0, max=1.0)) ** (1 / 2.4) * 219.0 / 255.0 + 16.0 / 255.0


@torch.no_grad()
def score_select(net, sel, device, amp) -> dict:
    net.eval()
    g0, g3, gc = [], [], []
    N = sel["in_y"].shape[0]
    for i in range(0, N, 8):
        iy, iuv, ty, tuv = batch(sel, None, 8, device, select=True, index=i)
        with torch.autocast(device_type=device.split(":")[0], dtype=torch.bfloat16, enabled=amp):
            py, puv = apply(net, iy, iuv)
        c = FRAMES // 2
        g0 += (psnr(py, ty) - psnr(iy[:, c], ty)).tolist()
        g3 += (psnr(lifted(py), lifted(ty)) - psnr(lifted(iy[:, c]), lifted(ty))).tolist()
        gc += (psnr(puv, tuv) - psnr(iuv[:, c], tuv)).tolist()
    net.train()
    r = {"gain0": float(np.mean(g0)), "gain3": float(np.mean(g3)), "gain_c": float(np.mean(gc)), "crops": N}
    r["score"] = (r["gain0"] + r["gain3"]) / 2
    return r


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--hours", type=float, default=5.0)
    ap.add_argument("--steps", type=int, default=10 ** 9, help="a cap besides the time budget (the smoke run)")
    ap.add_argument("--batch", type=int, default=16)
    ap.add_argument("--lr", type=float, default=3e-4)
    ap.add_argument("--select-every", type=int, default=2000)
    ap.add_argument("--device", default="cuda")
    ap.add_argument("--seed", type=int, default=25)
    ap.add_argument("--ram-gb", type=float, default=16.0, help="read the crops into memory up to this size")
    ap.add_argument("--channels", type=int, default=64, help="the model's width (v2: 64, v3: 96)")
    ap.add_argument("--blocks", type=int, default=2, help="residual blocks a level (v2: 2, v3: 3)")
    ap.add_argument("--detail", type=float, default=0.0, help="weight of the detail term (v3: 0.25)")
    ap.add_argument("--temporal", type=float, default=0.0, help="weight of the temporal term (v3: 0.5)")
    ap.add_argument("--train-probe", type=int, default=192, help="fixed training crops scored with select (0: none)")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    dev = a.device
    amp = dev.startswith("cuda")
    if amp:
        torch.backends.cudnn.benchmark = True
    torch.manual_seed(a.seed)
    tr, sel = load(a.data, "train", a.ram_gb), load(a.data, "select", a.ram_gb)
    arch = {"c": a.channels, "blocks": a.blocks}
    net = Net(**arch).to(dev).to(memory_format=torch.channels_last)
    two = a.detail > 0 or a.temporal > 0
    probe = None
    if a.train_probe:
        n_tr = tr["in_y"].shape[0]
        pidx = np.sort(np.random.default_rng(a.seed).choice(n_tr, size=min(a.train_probe, n_tr), replace=False))
        probe = {k: np.ascontiguousarray(np.asarray(v[pidx])) for k, v in tr.items()}
    opt = torch.optim.AdamW(net.parameters(), lr=a.lr, weight_decay=1e-4)
    state = {"step": 0, "elapsed": 0.0, "best": -1e9}
    last = os.path.join(a.out, "last.pt")
    if os.path.exists(last):
        ck = torch.load(last, map_location=dev)
        if ck.get("arch", {"c": 64, "blocks": 2}) != arch:
            raise SystemExit(f"{last} is a {ck.get('arch')} model, not {arch}: use another --out")
        net.load_state_dict(ck["net"]); opt.load_state_dict(ck["opt"]); state = ck["state"]
        print(f"resumed at step {state['step']} ({state['elapsed'] / 3600:.2f} h)", flush=True)
    budget = a.hours * 3600.0
    rng = np.random.default_rng(a.seed + state["step"])
    log = open(os.path.join(a.out, "log.jsonl"), "a", encoding="utf-8")
    json.dump({"args": vars(a), "arch": arch, "train_crops": int(tr["in_y"].shape[0]), "select_crops": int(sel["in_y"].shape[0]),
               "weights": sum(p.numel() for p in net.parameters())}, open(os.path.join(a.out, "run.json"), "w"), indent=1)
    t_start = time.time() - state["elapsed"]
    run_loss = []

    def save(path):
        torch.save({"net": net.state_dict(), "opt": opt.state_dict(), "state": state, "arch": arch}, path + ".tmp")
        os.replace(path + ".tmp", path)

    while state["step"] < a.steps:
        state["elapsed"] = time.time() - t_start
        if state["elapsed"] >= budget:
            break
        lr = a.lr * 0.5 * (1 + math.cos(math.pi * min(state["elapsed"] / budget, 1.0)))
        lr *= min(1.0, (state["step"] + 1) / 500)   # warm-up
        for g in opt.param_groups:
            g["lr"] = lr
        if two:
            iy, iuv, ty, tuv = batch(tr, rng, a.batch, dev, frames=FRAMES + 1)
            b = iy.shape[0]
            with torch.autocast(device_type=dev.split(":")[0], dtype=torch.bfloat16, enabled=amp):
                py, puv = apply(net, torch.cat([iy[:, :FRAMES], iy[:, 1:]]), torch.cat([iuv[:, :FRAMES], iuv[:, 1:]]))
            py, puv = py.float(), puv.float()
            tys, tuvs = torch.cat([ty[:, 0], ty[:, 1]]), torch.cat([tuv[:, 0], tuv[:, 1]])
            loss = loss_of(py, puv, tys, tuvs)
            if a.temporal:
                loss = loss + a.temporal * charb((py[b:] - py[:b]) - (ty[:, 1] - ty[:, 0]))
            if a.detail:
                loss = loss + a.detail * charb(detail_energy(py) - detail_energy(tys))
        else:
            iy, iuv, ty, tuv = batch(tr, rng, a.batch, dev)
            with torch.autocast(device_type=dev.split(":")[0], dtype=torch.bfloat16, enabled=amp):
                py, puv = apply(net, iy, iuv)
            loss = loss_of(py.float(), puv.float(), ty, tuv)
        opt.zero_grad(set_to_none=True)
        loss.backward()
        torch.nn.utils.clip_grad_norm_(net.parameters(), 1.0)
        opt.step()
        state["step"] += 1
        run_loss.append(float(loss.detach()))
        if state["step"] % 200 == 0:
            print(f"step {state['step']}  loss {np.mean(run_loss):.5f}  lr {lr:.2e}  {state['elapsed'] / 3600:.2f} h", flush=True)
            log.write(json.dumps({"step": state["step"], "loss": float(np.mean(run_loss)), "lr": lr, "hours": state["elapsed"] / 3600}) + "\n")
            log.flush()
            run_loss = []
        if state["step"] % a.select_every == 0 or state["step"] == a.steps:
            r = score_select(net, sel, dev, amp)
            r.update(step=state["step"], hours=state["elapsed"] / 3600)
            if probe is not None:
                r["train"] = score_select(net, probe, dev, amp)
            log.write(json.dumps({"select": r}) + "\n"); log.flush()
            print(f"  select: {r['gain0']:+.3f} dB at +0, {r['gain3']:+.3f} at +3, chroma {r['gain_c']:+.3f}"
                  + (f"   train: {r['train']['score']:+.3f}" if "train" in r else ""), flush=True)
            if r["score"] > state["best"]:
                state["best"] = r["score"]
                torch.save({"net": net.state_dict(), "select": r, "arch": arch}, os.path.join(a.out, "best.pt"))
            save(last)
    r = score_select(net, sel, dev, amp)
    r.update(step=state["step"], hours=state["elapsed"] / 3600, final=True)
    log.write(json.dumps({"select": r}) + "\n"); log.flush()
    if r["score"] > state["best"] or not os.path.exists(os.path.join(a.out, "best.pt")):
        state["best"] = r["score"]
        torch.save({"net": net.state_dict(), "select": r, "arch": arch}, os.path.join(a.out, "best.pt"))
    save(last)
    print(f"done: step {state['step']}, best select score {state['best']:.3f} dB", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
