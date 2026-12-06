#!/usr/bin/env python3
"""1.5 checklist row 19 (docs/PLAN_1_5.md Step 20): how large a gain each held-out set can show before training.

A gate of the form "95 % interval by bootstrap over shots, lower end above 0" passes only when the mean gain is larger
than the interval's half-width. The half-width is set by how much the gain varies from shot to shot and by the number
of shots. This reads the per-frame scores already on disk (reports/step20/curve_aware_rows.jsonl: the synthetic
Meridian and moves sets; realsdr_rows*.jsonl: the real-SDR set) and, for each set, gives the half-width of the
interval for several method differences, and so the smallest gain a registered gate on that set can detect.

    python tools/step20_gate_sizing.py   -> reports/step20/gate_sizing.md / .json
"""
from __future__ import annotations

import json
import sys
from collections import defaultdict
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
import step10_baselines as s10  # noqa: E402

OUT = REPO / "reports" / "step20"
EVS = ("pu_-3ev", "pu_+3ev")


def load(pattern: str) -> list[dict]:
    return [json.loads(l) for p in sorted(OUT.glob(pattern)) for l in p.read_text().splitlines() if l.strip()]


def halfwidth(rows, a, b, ev, key="shot"):
    diffs = defaultdict(list)
    for r in rows:
        m = r.get("methods", {})
        if a in m and b in m:
            diffs[r[key]].append(m[b][ev] - m[a][ev])
    if len(diffs) < 3:
        return None
    mean, lo, hi = s10.cluster_bootstrap(diffs, seed=20261205)
    sd = float(np.std([np.mean(v) for v in diffs.values()], ddof=1))
    return {"shots": len(diffs), "mean": round(mean, 2), "half_width": round((hi - lo) / 2, 2), "shot_sd": round(sd, 2)}


def main() -> int:
    syn = load("curve_aware_rows.jsonl")
    real = load("realsdr_rows*.jsonl")
    sets = {
        "Meridian, synthetic SDR (Steps 10-17's gate set)": ([r for r in syn if r.get("kind") == "meridian"],
            [("shoulder", "bt1886"), ("shoulder", "oracle"), ("shoulder", "app")]),
        "camera moves, synthetic SDR": ([r for r in syn if r.get("kind") == "moves"], [("shoulder", "bt1886"), ("shoulder", "oracle")]),
        "real SDR, Meridian + Sol Levante (frozen 5 Dec)": (real, [("bt1886_shoulder", "bt1886"), ("bt1886_shoulder", "reinhard"),
                                                                   ("bt1886_shoulder", "hable")]),
        "real SDR, Meridian only": ([r for r in real if r.get("title") == "Meridian"], [("bt1886_shoulder", "bt1886"),
                                                                                       ("bt1886_shoulder", "reinhard")]),
    }
    res, L = {}, ["# Row 19: the smallest gain each held-out set can show (PU21-PSNR, dB)", "",
                  "A gate 'lower end of the 95 % interval (bootstrap over shots) above 0' passes only when the mean gain is "
                  "above the interval's half-width. Half-widths measured on differences already scored; shot SD = the spread "
                  "of the per-shot mean gain.", "", "| set | shots | difference | -3 EV half-width (shot SD) | +3 EV half-width (shot SD) |",
                  "|---|---|---|---|---|"]
    for name, (rows, pairs) in sets.items():
        res[name] = {}
        for a, b in pairs:
            hw = {ev: halfwidth(rows, a, b, ev) for ev in EVS}
            res[name][f"{b} vs {a}"] = hw
            if hw["pu_-3ev"]:
                c = lambda h: f"{h['half_width']:.2f} ({h['shot_sd']:.2f})" if h else "-"
                L.append(f"| {name} | {hw['pu_-3ev']['shots']} | {b} vs {a} | {c(hw['pu_-3ev'])} | {c(hw['pu_+3ev'])} |")
    L += ["", "Reading: a model's gain must exceed the half-width of its set to pass. Earlier results for scale: Step 10 "
          "+0.85 dB on synthetic Meridian (passed there), Step 9 +0.17, Step 13 val +0.16, Step 17 -0.10."]
    (OUT / "gate_sizing.json").write_text(json.dumps(res, indent=1))
    (OUT / "gate_sizing.md").write_text("\n".join(L) + "\n")
    print("\n".join(L))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
