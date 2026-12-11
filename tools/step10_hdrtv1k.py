#!/usr/bin/env python3
"""1.5 Step 10, gate part (3): the candidate on the paper's 39 HDRTV1K test frames (paper/evidence/
hdrtv1k_frames_hdrtvdm.json: every third frame of the published test split), written as HDRTV1K-convention PQ PNGs
for training/bench_hdrtv1k.py to score. The gate: PQ-PSNR 27.33 dB or better (HDRTVDM 34.66, half the 14.66 dB gap).

    python tools/step10_hdrtv1k.py --checkpoint runs/step10_v1/best.pt --sdr-dir <HDRTV1K test_sdr> --out bench/step10_tv
    python -m training.bench_hdrtv1k score --gt-dir <HDRTV1K test_hdr> --out bench/step10_tv --every 3

Writes methods/step10 (the candidate) and methods/analytic_shoulder (the 1.5 default) under --out. A frame is a still
here (HDRTV1K's test split is single frames): its window is the frame repeated.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--checkpoint", required=True)
    ap.add_argument("--sdr-dir", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--device", default="cuda")
    a = ap.parse_args(argv)
    import torch
    from rudra.hdr10 import pq_oetf
    from training.bench_hdrtv1k import pq_to_code, read_sdr, write_u16_rgb
    from training.step10_common import WINDOW
    from training.step10_model import Step10Net, analytic_shoulder
    frames = sorted(json.loads((REPO / "paper" / "evidence" / "hdrtv1k_frames_hdrtvdm.json").read_text(encoding="utf-8")))
    ck = torch.load(a.checkpoint, map_location=a.device, weights_only=True)
    net = Step10Net(width=ck["config"]["width"]).to(a.device).eval()
    net.load_state_dict(ck["model"])
    sdr_dir, out = Path(a.sdr_dir), Path(a.out) / "methods"
    files = {p.stem: p for p in sdr_dir.iterdir() if p.suffix.lower() in (".png", ".tif", ".tiff")}
    missing = [f for f in frames if f not in files]
    if missing:
        sys.exit(f"{len(missing)} of the paper's frames are not in {sdr_dir}, e.g. {missing[:3]}")
    for stem in frames:
        rgb = read_sdr(files[stem])
        x = torch.from_numpy(rgb).permute(2, 0, 1)[None, None].repeat(1, WINDOW, 1, 1, 1).to(a.device)
        h, w = x.shape[-2:]
        x = torch.nn.functional.pad(x.flatten(0, 1), (0, (-w) % 8, 0, (-h) % 8), mode="replicate").unflatten(0, (1, WINDOW))
        with torch.no_grad():
            cand = net.hdr(x)[0, :, :h, :w].permute(1, 2, 0).float().cpu().numpy()
            base = analytic_shoulder(x[:, WINDOW // 2])[0, :, :h, :w].permute(1, 2, 0).float().cpu().numpy()
        for name, nits in (("step10", cand), ("analytic_shoulder", base)):
            write_u16_rgb(out / name / f"{stem}.png", pq_to_code(pq_oetf(np.clip(nits, 0.0, 10000.0))))
        print(stem, flush=True)
    for name, what in (("step10", f"Step 10 candidate {a.checkpoint}"), ("analytic_shoulder", "the 1.5 default (BT.1886 shoulder)")):
        (out / f"{name}.run.json").write_text(json.dumps({"method": what, "frames": len(frames)}, indent=1), encoding="utf-8")
    print(f"{len(frames)} frames written under {out}; now: python -m training.bench_hdrtv1k score --gt-dir <test_hdr> --out {a.out} --every 3")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
