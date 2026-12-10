"""Step 25 (1.5) diagnosis: is the select set a fair stand-in for the gate?

step25_v2 scored +0.79 dB on its select crops and -2.3 dB on the held-out test clips. This scores one checkpoint
with train.py's own select scoring on three sets of 256 x 256 crops, built the same way:
  train   a random sample of the training crops (what the model was fitted on)
  select  all the select crops (what best.pt was chosen on)
  test    crops cut from the held-out test clips (the val-split scenes evaluate.py gates on), 16-px aligned,
          not flat, five frames round the clip's centre, from each of the three web encodes

Reading it: train ~ select >> test means the model memorised and select shares content with training (select is
not a fair stand-in for the gate). train ~ select ~ test (all negative) would instead point at the test pairs.

It also runs the do-nothing check: a zero model (the tail is zero, so the output is the input exactly) through
evaluate.py's clean-and-measure path on one test pair. Any gain other than 0.000 means the ffmpeg on this machine
changes the codes on the way (the scoring would then be suspect, not the model).

  python tools/compression_model/diagnose_select.py --checkpoint runs/step25_v2/best.pt \
      --data G:/rudra_training/ccm_1_5b --name step25_v2_diagnose
"""
from __future__ import annotations

import argparse
import glob
import json
import os
import subprocess
import sys

import numpy as np
import torch

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import evaluate as E  # noqa: E402
from model import FRAMES, Net  # noqa: E402
from train import load, score_select  # noqa: E402

CROP = 256


def subset(d: dict, n: int, rng: np.random.Generator) -> dict:
    N = d["in_y"].shape[0]
    idx = np.sort(rng.choice(N, size=min(n, N), replace=False))
    return {k: np.ascontiguousarray(np.asarray(v[idx])) for k, v in d.items()}


def decode10(path: str, w: int, h: int) -> tuple[np.ndarray, np.ndarray]:
    a = np.frombuffer(subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-f", "rawvideo", "-pix_fmt", "yuv420p10le", "-"],
                                     stdout=subprocess.PIPE, check=True).stdout, np.uint16)
    ny, nc = w * h, (w // 2) * (h // 2)
    n = a.size // (ny + 2 * nc)
    a = a[: n * (ny + 2 * nc)].reshape(n, ny + 2 * nc)
    return a[:, :ny].reshape(n, h, w), a[:, ny:].reshape(n, 2, h // 2, w // 2)


def test_crops(data: str, per_pair: int, rng: np.random.Generator) -> tuple[dict, list[str]]:
    """Crops from the test clips in the training arrays' layout: in 8-bit codes, targets 10-bit codes, FRAMES frames."""
    iy, iuv, ty, tuv, names = [], [], [], [], []
    for p in E.test_pairs(data):
        w, h = E.size_of(p["ref"])
        if h < CROP or w < CROP:
            continue
        ry, ruv = decode10(p["ref"], w, h)
        ey, euv = E.decode8(p["enc"], w, h)
        n = min(len(ry), len(ey))
        if n < FRAMES:
            continue
        s = (n - FRAMES) // 2
        c = s + FRAMES // 2
        got = 0
        for _ in range(per_pair * 10):
            if got == per_pair:
                break
            y0 = int(rng.integers(0, (h - CROP) // 16 + 1)) * 16
            x0 = int(rng.integers(0, (w - CROP) // 16 + 1)) * 16
            t = ry[c, y0:y0 + CROP, x0:x0 + CROP]
            if int(t.max()) - int(t.min()) < 8 * 4:   # build_data's "nothing to learn" test, in 10-bit codes
                continue
            iy.append(ey[s:s + FRAMES, y0:y0 + CROP, x0:x0 + CROP])
            iuv.append(euv[s:s + FRAMES, :, y0 // 2:(y0 + CROP) // 2, x0 // 2:(x0 + CROP) // 2])
            ty.append(ry[s:s + FRAMES, y0:y0 + CROP, x0:x0 + CROP])
            tuv.append(ruv[s:s + FRAMES, :, y0 // 2:(y0 + CROP) // 2, x0 // 2:(x0 + CROP) // 2])
            names.append(p["id"])
            got += 1
    d = {"in_y": np.stack(iy), "in_uv": np.stack(iuv), "tg_y": np.stack(ty), "tg_uv": np.stack(tuv)}
    return d, names


def identity_check(data: str, device: str) -> dict | None:
    pairs = E.test_pairs(data)
    if not pairs:
        return None
    p = pairs[0]
    w, h = E.size_of(p["ref"])
    net = Net().to(device).eval()   # the tail starts at zero: the output is the input exactly
    out = os.path.join(data, "_diagnose_identity.mkv")
    E.clean(net, p["enc"], out, w, h, device)
    a, b = E.compare(p["ref"], p["enc"], w, h), E.compare(p["ref"], out, w, h)
    os.remove(out)
    return {"pair": p["id"], "gain0": b["psnr0"] - a["psnr0"], "gain3": b["psnr3"] - a["psnr3"],
            "gain_c": b["psnr_c"] - a["psnr_c"]}


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--checkpoint", required=True)
    ap.add_argument("--data", required=True)
    ap.add_argument("--name", default="step25_diagnose")
    ap.add_argument("--reports", default=os.path.join(REPO, "reports"))
    ap.add_argument("--device", default="cuda")
    ap.add_argument("--train-crops", type=int, default=192)
    ap.add_argument("--test-crops-per-pair", type=int, default=4)
    ap.add_argument("--seed", type=int, default=25)
    ap.add_argument("--ram-gb", type=float, default=0.0, help="0: map the training arrays (only the sample is read)")
    a = ap.parse_args()
    dev = a.device
    amp = dev.startswith("cuda")
    rng = np.random.default_rng(a.seed)
    ck = torch.load(a.checkpoint, map_location=dev)
    net = Net(**ck.get("arch", {})).to(dev).eval()
    net.load_state_dict(ck["net"])

    rows = {}
    print("train crops ...", flush=True)
    rows["train"] = score_select(net, subset(load(a.data, "train", a.ram_gb), a.train_crops, rng), dev, amp)
    print("select crops ...", flush=True)
    rows["select"] = score_select(net, load(a.data, "select", 1e9), dev, amp)
    print("test crops ...", flush=True)
    td, names = test_crops(a.data, a.test_crops_per_pair, rng)
    rows["test"] = score_select(net, td, dev, amp)
    by_enc = {}
    for enc in sorted({n.split("|")[1] for n in names}):
        keep = np.array([n.split("|")[1] == enc for n in names])
        by_enc[enc] = score_select(net, {k: v[keep] for k, v in td.items()}, dev, amp)
    print("do-nothing check ...", flush=True)
    ident = identity_check(a.data, dev)

    verdict = []
    tr, se, te = rows["train"]["score"], rows["select"]["score"], rows["test"]["score"]
    if tr - te > 1.0 and se - te > 1.0:
        verdict.append("Select and train both beat test by more than 1 dB: the model memorised, and select is not a "
                       "fair stand-in for the gate.")
    elif abs(se - te) <= 0.3:
        verdict.append("Select and test agree: select is fair; the gap at the gate comes from elsewhere (full frames, "
                       "the clip ends, rounding).")
    else:
        verdict.append("Mixed: read the numbers below.")
    if ident is not None:
        ok = max(abs(ident[k]) for k in ("gain0", "gain3", "gain_c")) < 0.005
        verdict.append("Do-nothing check: " + ("0 dB, the scoring path is exact on this machine." if ok else
                       f"NOT 0 dB ({ident['gain0']:+.3f} / {ident['gain3']:+.3f}, chroma {ident['gain_c']:+.3f}): "
                       "this ffmpeg changes the codes; fix the scoring before trusting any gate."))

    os.makedirs(a.reports, exist_ok=True)
    json.dump({"checkpoint": a.checkpoint, "rows": rows, "test_by_encode": by_enc, "identity": ident, "verdict": verdict},
              open(os.path.join(a.reports, a.name + ".json"), "w"), indent=1)
    f = lambda r: f"{r['gain0']:+.3f} | {r['gain3']:+.3f} | {r['gain_c']:+.3f} | {r['crops']}"
    md = [f"# {a.name}: train vs select vs test crops", "", f"Checkpoint: `{a.checkpoint}`", "",
          *[f"**{v}**" for v in verdict], "",
          "| crops | gain +0 dB | gain +3 dB | chroma dB | crops |", "|---|---|---|---|---|"]
    md += [f"| {k} | {f(r)} |" for k, r in rows.items()]
    md += ["", "## Test crops by encode", "", "| encode | gain +0 dB | gain +3 dB | chroma dB | crops |", "|---|---|---|---|---|"]
    md += [f"| {k} | {f(r)} |" for k, r in by_enc.items()]
    if ident is not None:
        md += ["", f"Do-nothing check on {ident['pair']}: {ident['gain0']:+.4f} dB at +0, {ident['gain3']:+.4f} at +3, "
               f"chroma {ident['gain_c']:+.4f}."]
    open(os.path.join(a.reports, a.name + ".md"), "w", encoding="utf-8").write("\n".join(md) + "\n")
    print("\n".join(md))
    return 0


if __name__ == "__main__":
    sys.exit(main())
