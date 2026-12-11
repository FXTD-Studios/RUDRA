"""Step 25 (1.5) gap diagnosis, 10 Dec 2026: where do v3's 0.4 dB between the select crops (+0.86 / +0.71) and the
held-out test clips (+0.46 / +0.39) go?

The select crops and the test clips differ in more than their footage:
  select  train-split shots, exposure drawn from -1.5 to +0.5 EV, encodes drawn (x264 CRF 18-34 / x265 CRF 20-36,
          presets veryfast to slow)
  test    val-split shots at 0 EV, the three fixed web encodes (x264 CRF 20 and 28, x265 CRF 30, preset medium)
This scores one checkpoint (no training) on:
  A  the select crops, each segment on its own, grouped by its drawn exposure, CRF and preset (build_log.jsonl)
  B  the select shots made again as test clips are (0 EV, the three web encodes): unseen footage, test settings
  C  8 training shots made again as test clips are: footage the model was fitted on, test settings
  T  the held-out test clips (the reference, as diagnose_select cuts them)
Reading it: B ~ C ~ T means the footage is not the gap: the select set's drawn exposures and encodes are easier to
gain on than the web encodes, and the model's real gain on those encodes is about T. B ~ select >> T means the test
footage itself is harder (a footage gap). C >> B ~ T means memorised training footage (a generalisation gap).
None of this changes or re-scores the gate; T's clips are read only as diagnose_select already reads them.

  python tools/compression_model/gap_diagnose.py --checkpoint runs/step25_v3/best.pt --data G:/rudra_training/ccm_1_5c \
      --records G:/datasets/corpora/rudra_1_5_mix2/fxtd_camera --out G:/rudra_training/ccm_gapdiag
"""
from __future__ import annotations

import argparse
import glob
import json
import os
import random
import sys
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor

import numpy as np
import torch

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import build_data as B  # noqa: E402
from diagnose_select import test_crops  # noqa: E402
from model import Net  # noqa: E402
from train import score_select  # noqa: E402


def remake_as_test(job_shots, out_root, eval_frames, workers):
    """Each shot made the way build_data makes a test clip (0 EV, its own drawn grade, the three web encodes)."""
    jobs = []
    rng = random.Random(20261210)
    for s in job_shots:
        n = s["frames"]
        count = min(eval_frames, n) if s["kind"] == "exr" else eval_frames
        st = max(0, (n - count) // 2)
        jobs.append({"role": "test", "shot": s, "start": st, "count": count, "seed": rng.randrange(1 << 30),
                     "id": f"{s['hash']}_{st:05d}"})
    os.makedirs(os.path.join(out_root, "test"), exist_ok=True)
    with ProcessPoolExecutor(max_workers=max(1, workers)) as pool:
        for info in pool.map(B.segment, jobs, [out_root] * len(jobs), [24] * len(jobs)):
            print("  made", info.get("id"), info.get("seconds", "skipped"), flush=True)


def crf_bucket(name: str) -> str:
    try:
        crf = int(name.split("_crf")[1].split("_")[0])
    except (IndexError, ValueError):
        return "?"
    return "CRF <= 24" if crf <= 24 else "CRF 25-30" if crf <= 30 else "CRF >= 31"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--checkpoint", required=True)
    ap.add_argument("--data", required=True)
    ap.add_argument("--records", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--name", default="step25_gap_diagnose")
    ap.add_argument("--reports", default=os.path.join(REPO, "reports"))
    ap.add_argument("--device", default="cuda")
    ap.add_argument("--train-shots", type=int, default=8)
    ap.add_argument("--per-pair", type=int, default=4)
    ap.add_argument("--workers", type=int, default=6)
    a = ap.parse_args()
    dev, amp = a.device, a.device.startswith("cuda")
    ck = torch.load(a.checkpoint, map_location=dev)
    net = Net(**ck.get("arch", {})).to(dev).eval()
    net.load_state_dict(ck["net"])

    # ---- A: the select crops by their drawn settings
    log = {}
    for l in open(os.path.join(a.data, "build_log.jsonl"), encoding="utf-8"):
        r = json.loads(l)
        if "error" not in r and not r.get("skipped"):
            log[r["id"]] = r
    groups = defaultdict(list)
    sel_scenes, train_scenes = set(), set()
    for rid, r in log.items():
        (sel_scenes if r["role"] == "select" else train_scenes if r["role"] == "train" else set()).add(r["scene"])
    for f in sorted(glob.glob(os.path.join(a.data, "select", "*.npz"))):
        rid = os.path.basename(f)[:-4]
        info = log.get(rid)
        if not info:
            continue
        with np.load(f) as z:
            d = {k: np.ascontiguousarray(z[k]) for k in ("in_y", "in_uv", "tg_y", "tg_uv")}
        if d["in_y"].shape[1] < 5:
            continue
        r = score_select(net, d, dev, amp)
        enc, ev = info.get("encode", "?"), float(info.get("ev", 0.0))
        preset = enc.rsplit("_", 1)[-1]
        test_like = (-0.25 <= ev) and preset == "medium" and crf_bucket(enc) in ("CRF <= 24", "CRF 25-30")
        for key in ("all", "EV < -0.75" if ev < -0.75 else "EV >= -0.75", crf_bucket(enc), "preset " + preset,
                    enc.split("_")[0], "test-like (EV >= -0.25, medium, CRF <= 30)" if test_like else None):
            if key:
                groups[key].append((r, d["in_y"].shape[0]))
        print(f"  select {rid} {enc} EV {ev:+.2f}: {r['gain0']:+.3f} / {r['gain3']:+.3f}", flush=True)

    def pool(rows):
        n = sum(c for _, c in rows)
        return {k: sum(r[k] * c for r, c in rows) / n for k in ("gain0", "gain3", "gain_c")} | {"crops": n} if n else None

    A = {k: pool(v) for k, v in sorted(groups.items())}

    # ---- B and C: familiar and unseen footage remade at the test settings
    shots = {s["hash"]: s for s in B.load_shots(a.records)}
    sel = [shots[h] for h in sorted(sel_scenes) if h in shots]
    rng = random.Random(25)
    tr = sorted(h for h in train_scenes if h in shots)
    rng.shuffle(tr)
    trn = [shots[h] for h in tr[: a.train_shots]]
    print(f"remaking {len(sel)} select shots and {len(trn)} training shots as test clips ...", flush=True)
    remake_as_test(sel, os.path.join(a.out, "select_at_test"), 32, a.workers)
    remake_as_test(trn, os.path.join(a.out, "train_at_test"), 32, a.workers)
    rows = {}
    for key, root in (("B select shots, test settings", os.path.join(a.out, "select_at_test")),
                      ("C training shots, test settings", os.path.join(a.out, "train_at_test")),
                      ("T held-out test clips", a.data)):
        td, names = test_crops(root, a.per_pair, np.random.default_rng(25))
        rows[key] = score_select(net, td, dev, amp) if td["in_y"].shape[0] else None
        print(key, rows[key], flush=True)

    # ---- reading
    t = rows["T held-out test clips"]["score"]
    b = rows["B select shots, test settings"]["score"]
    c = rows["C training shots, test settings"]["score"]
    sel_all = (A["all"]["gain0"] + A["all"]["gain3"]) / 2
    if abs(b - t) <= 0.15 and abs(c - t) <= 0.2:
        verdict = (f"The footage is not the gap: at the web encodes' settings the select shots ({b:+.2f}), the training "
                   f"shots ({c:+.2f}) and the held-out clips ({t:+.2f}) score alike. The select crops ({sel_all:+.2f}) "
                   "are easier because of their drawn exposures and encodes; the model's real gain on these encodes "
                   "is about the held-out one.")
    elif c - b > 0.2:
        verdict = f"Memorised: training shots {c:+.2f} against unseen {b:+.2f} and held-out {t:+.2f} at the same settings."
    elif b - t > 0.2:
        verdict = f"A footage gap: unseen select shots {b:+.2f} against held-out {t:+.2f} at the same settings."
    else:
        verdict = "Mixed: read the numbers below."
    os.makedirs(a.reports, exist_ok=True)
    json.dump({"checkpoint": a.checkpoint, "A_select_by_setting": A, "rows": rows, "verdict": verdict},
              open(os.path.join(a.reports, a.name + ".json"), "w"), indent=1)
    f = lambda r: "n/a" if not r else f"{r['gain0']:+.3f} | {r['gain3']:+.3f} | {r['gain_c']:+.3f} | {r['crops']}"
    md = [f"# {a.name}", "", f"Checkpoint: `{a.checkpoint}`", "", f"**{verdict}**", "",
          "## Same settings, three kinds of footage (crops, 5 frames round the clip's centre)", "",
          "| footage | gain +0 dB | gain +3 dB | chroma dB | crops |", "|---|---|---|---|---|"]
    md += [f"| {k} | {f(r)} |" for k, r in rows.items()]
    md += ["", "## The select crops by their drawn settings", "", "| group | gain +0 dB | gain +3 dB | chroma dB | crops |",
           "|---|---|---|---|---|"]
    md += [f"| {k} | {f(r)} |" for k, r in A.items()]
    open(os.path.join(a.reports, a.name + ".md"), "w", encoding="utf-8").write("\n".join(md) + "\n")
    print("\n".join(md))
    return 0


if __name__ == "__main__":
    sys.exit(main())
