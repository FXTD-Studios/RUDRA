#!/usr/bin/env python3
"""1.5 checklist row 20, diagnosis only (no setting is chosen here): where does the master's own flicker on the check
shots come from? The meter is tools/step10_flicker.py's (gate T: pixels the SDR clips, max code >= 250, that hold
still, no channel moving more than 2 codes since the frame before; p95 of the change of log2 luminance).

Per shot: T p95 through the 1.5 default (BT.1886 shoulder, tools/step10_baselines.analytic) and through plain BT.1886,
and the share of the meter's pixels whose codes moved 0, 1 or 2 codes, with each group's own p95.

    python tools/row20_flicker_diagnose.py --video D:\\video [--width 960]  -> reports/row20/diagnose.md / .json
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
import step10_flicker as fl  # noqa: E402
import step10_baselines as s10  # noqa: E402

OUT = REPO / "reports" / "row20"


def p95(v: np.ndarray):
    return None if v.size == 0 else float(np.percentile(v, 95))


def shot(movie: Path, width: int) -> dict:
    prev = None
    d = {"shoulder": [], "bt1886": []}
    moved = []
    nframes = 0
    for f in fl.frames(movie, width):
        nframes += 1
        codes = f.astype(np.float32) / 255.0
        ys = (s10.analytic(codes, True) @ fl.W2020).astype(np.float32)
        yb = (s10.analytic(codes, False) @ fl.W2020).astype(np.float32)
        if prev is not None:
            pc, pys, pyb = prev
            mv = np.abs(f.astype(np.int16) - pc.astype(np.int16)).max(-1)
            still = (f.max(-1) >= fl.CLIP_CODE) & (mv <= fl.STILL_CODES) & (ys > 0) & (pys > 0) & (yb > 0) & (pyb > 0)
            if still.any():
                d["shoulder"].append(np.abs(np.log2(ys[still]) - np.log2(pys[still])))
                d["bt1886"].append(np.abs(np.log2(yb[still]) - np.log2(pyb[still])))
                moved.append(mv[still])
        prev = (f, ys, yb)
    row = {"shot": movie.name, "frames": nframes}
    if not moved:
        row["pixels"] = 0
        return row
    ds, db, mv = np.concatenate(d["shoulder"]), np.concatenate(d["bt1886"]), np.concatenate(moved)
    row.update(pixels=int(mv.size), shoulder_p95=p95(ds), bt1886_p95=p95(db),
               by_codes_moved={str(k): {"share": round(float((mv == k).mean()), 4), "shoulder_p95": p95(ds[mv == k]),
                                        "bt1886_p95": p95(db[mv == k])} for k in (0, 1, 2)})
    return row


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--width", type=int, default=960)
    ap.add_argument("--only", nargs="*", default=None)
    a = ap.parse_args(argv)
    OUT.mkdir(parents=True, exist_ok=True)
    cache = OUT / "diagnose_rows.jsonl"
    done = {json.loads(l)["shot"] for l in cache.read_text().splitlines() if l.strip()} if cache.exists() else set()
    for mv in sorted(p for p in Path(a.video).iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mxf")):
        if mv.name in done or (a.only and mv.name not in a.only):
            continue
        r = shot(mv, a.width)
        with cache.open("a") as f:
            f.write(json.dumps(r) + "\n")
        print(r["shot"], r.get("shoulder_p95"), r.get("bt1886_p95"), flush=True)
    rows = [json.loads(l) for l in cache.read_text().splitlines() if l.strip()]
    L = ["# Row 20 diagnosis: the master's own flicker (gate T) through the shoulder and through plain BT.1886", "",
         "T p95 in stops over still clipped pixels (python analytic master, no clean skies, so the levels sit above the "
         "Step 15 gate's). Codes moved: the largest channel change since the frame before, among the meter's pixels.", "",
         "| shot | shoulder | BT.1886 | moved 0: share, shoulder / BT.1886 | moved 1 | moved 2 |", "|---|---|---|---|---|---|"]
    f2 = lambda v: "-" if v is None else f"{v:.3f}"
    for r in sorted(rows, key=lambda r: r["shot"].lower()):
        if not r.get("pixels"):
            L.append(f"| {r['shot']} | no still clipped pixels | | | | |")
            continue
        b = r["by_codes_moved"]
        cells = [f"{b[k]['share'] * 100:.0f} %, {f2(b[k]['shoulder_p95'])} / {f2(b[k]['bt1886_p95'])}" for k in ("0", "1", "2")]
        L.append(f"| {r['shot']} | {f2(r['shoulder_p95'])} | {f2(r['bt1886_p95'])} | " + " | ".join(cells) + " |")
    (OUT / "diagnose.json").write_text(json.dumps(rows, indent=1))
    (OUT / "diagnose.md").write_text("\n".join(L) + "\n")
    print("\n".join(L))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
