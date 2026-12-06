#!/usr/bin/env python3
"""1.5 checklist row 24a (configs/experiments/row24a_default_source_1_5.json): the Source menu entries on the ten check
shots, which have no HDR truth: flicker (tools/step10_flicker.Meter, gate (4)), and how each changes dark pixels
against mid-tones compared with the shoulder (camera video is not a graded HDR trim).

    python tools/row24a_check_shots.py --only 01V [--video D:\\video] [--entries reinhard,hable]
    python tools/row24a_check_shots.py --report  -> reports/row24a/check_shots.md
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO))
import step10_flicker as fl  # noqa: E402
import step20_realsdr as rs  # noqa: E402

OUT = REPO / "reports" / "row24a"


def run(movie: Path, entries: list[str]) -> dict:
    keys = ["bt1886_shoulder"] + [e for e in entries if e != "bt1886_shoulder"]
    meters = {k: fl.Meter() for k in keys}
    dark = {k: [] for k in keys}
    share = []
    for i, f in enumerate(fl.frames(movie, 960)):
        c = f.astype(np.float32) / 255.0
        preds = {k: rs.predict(c, rs.MENU[k]) for k in keys}
        for k in keys:
            meters[k].add(f, preds[k].astype(np.float32))
        if i % 8 == 0:
            m = c.max(-1)
            d, mid = m < 0.1, (m >= 0.4) & (m <= 0.6)
            share.append(float(d.mean()))
            yb = preds["bt1886_shoulder"] @ fl.W2020
            for k in keys:
                y = preds[k] @ fl.W2020
                if d.any() and mid.any():
                    r = np.log2(np.maximum(y, 1e-9) / np.maximum(yb, 1e-9))
                    dark[k].append(float(np.median(r[d]) - np.median(r[mid])))
    return {"shot": movie.name, "dark_share": float(np.mean(share)) if share else None,
            "t_p95": {k: meters[k].p95()[0] for k in keys},
            "dark_lift_vs_mid_stops": {k: (float(np.mean(v)) if v else None) for k, v in dark.items()}}


def report() -> int:
    rows = [json.loads(p.read_text()) for p in sorted(OUT.glob("shot_*.json"))]
    keys = list(rows[0]["t_p95"]) if rows else []
    f3 = lambda v: "-" if v is None else f"{v:.3f}"
    L = ["# Row 24a: Source menu entries on the check shots (no HDR truth)", "",
         "T = flicker p95 (stops) on still clipped pixels. Dark lift = how many stops brighter than the shoulder pixels "
         "under code 0.1 come out, beyond the mid-tones' own change (positive = lifted blacks).", "",
         "| shot | dark share | " + " | ".join(f"T {k}" for k in keys) + " | " + " | ".join(f"dark lift {k}" for k in keys[1:]) + " |",
         "|---|---|" + "---|" * (2 * len(keys) - 1)]
    worst = {k: -9.0 for k in keys[1:]}
    for r in rows:
        L.append(f"| {r['shot']} | {f3(r['dark_share'])} | " + " | ".join(f3(r["t_p95"][k]) for k in keys) + " | "
                 + " | ".join(f3(r["dark_lift_vs_mid_stops"][k]) for k in keys[1:]) + " |")
        for k in keys[1:]:
            if r["t_p95"][k] is not None and r["t_p95"]["bt1886_shoulder"] is not None:
                worst[k] = max(worst[k], r["t_p95"][k] - r["t_p95"]["bt1886_shoulder"])
    L += ["", "Gate (4), worst flicker change against the shoulder: " + ", ".join(
        f"{k} {v:+.3f} ({'PASS' if v <= 0.01 else 'FAIL'})" for k, v in worst.items())]
    (OUT / "check_shots.md").write_text("\n".join(L) + "\n")
    (OUT / "check_shots.json").write_text(json.dumps({"rows": rows, "worst_flicker_change": worst}, indent=1))
    print("\n".join(L))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--only", default="")
    ap.add_argument("--entries", default="reinhard,hable")
    ap.add_argument("--report", action="store_true")
    a = ap.parse_args(argv)
    if a.report:
        return report()
    OUT.mkdir(parents=True, exist_ok=True)
    for mv in sorted(p for p in Path(a.video).iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mxf")):
        if a.only and mv.stem != a.only:
            continue
        r = run(mv, a.entries.split(","))
        (OUT / f"shot_{mv.stem}.json").write_text(json.dumps(r))
        print(json.dumps(r), flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
