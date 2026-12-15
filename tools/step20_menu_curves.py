#!/usr/bin/env python3
"""1.5 checklist row 17a, design study (val splits only): can the Source menu carry BT.2390, ACES 1 and ACES 2 as
the engine's per-channel table, or do they need a new engine mode?

The engine's Source curve is one value per 8-bit code, applied to R, G and B alike (core/source_curve.hpp). BT.2390
works on max(R, G, B) and keeps the ratios; the ACES views mix the channels. A table can only hold each curve's
neutral axis (its inverse of a grey ramp). This scores, on the training pairs' val splits (Meridian and every test
split untouched), for the frames made with those three curves:

  shoulder     the 1.5 default
  exact        the frame's own exact inverse (tools/step16_curves.invert: OCIO for ACES, max-RGB for BT.2390)
  table        the neutral-axis table of the frame's own candidate, applied per channel (256 knots, log2-linear)
  table_1000   BT.2390 only: the table at a 1000-nit master, whatever the frame's (one menu entry)
  table_4000   BT.2390 only: the same at 4000 nits

Scorer: tools/step16_source_curve.score_pred (luminance PU21-PSNR at -3 / +3 EV after one mid-tone exposure fit).
If `table` keeps most of `exact`'s gain, the menu entries are tables (no new engine path); if not, a new mode.

    python tools/step20_menu_curves.py run [--path-map G:\\=/mnt/g/] [--budget 160]     (resumes)
    python tools/step20_menu_curves.py report      -> reports/step20/menu_curves_val.md / .json
"""
from __future__ import annotations

import argparse
import json
import sys
import time
from collections import defaultdict
from functools import lru_cache
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO))
import step9_baselines as b9  # noqa: E402
import step10_baselines as s10  # noqa: E402
import step16_curves as sc  # noqa: E402
import step16_source_curve as s16  # noqa: E402

OUT = REPO / "reports" / "step20"
CACHE = OUT / "menu_curves_val_rows.jsonl"
CURVES = ("aces1", "aces2", "bt2390")
WIDTH = 960
EVS = ("pu_-3ev", "pu_+3ev")
KNOTS = np.arange(256) / 255.0


@lru_cache(maxsize=None)
def table_log2(cid: str) -> np.ndarray:
    """log2 of the candidate's inverse of a grey ramp at the 256 codes (the engine's knots)."""
    cand = sc.parse_candidate(cid)
    g = sc.invert(KNOTS[:, None].repeat(3, 1), cand).astype(np.float64)[:, 1]
    return np.log2(np.maximum(g, 1e-8))


def app_aces_log2() -> np.ndarray:
    """The menu's existing ACES entry (core/src/baseline.cpp inverse_aces_approx of the sRGB-decoded code)."""
    A, B, C, D, E = 2.51, 0.03, 2.43, 0.59, 0.14
    x = np.clip(KNOTS, 0.0, 1.0)
    y = np.clip(np.where(x <= 0.04045, x / 12.92, ((x + 0.055) / 1.055) ** 2.4), 0.0, 0.995)
    qa, qb, qc = y * C - A, y * D - B, y * E
    s = np.sqrt(np.maximum(qb * qb - 4 * qa * qc, 0.0))
    den = np.minimum(2 * qa, -1e-7)
    return np.log2(np.maximum(np.maximum((-qb - s) / den, (-qb + s) / den), 1e-8))


def apply_table(codes: np.ndarray, cid: str) -> np.ndarray:
    t = app_aces_log2() if cid == "app_aces" else table_log2(cid)
    return np.exp2(np.interp(np.clip(codes, 0.0, 1.0), KNOTS, t)).astype(np.float32)


def methods_for(own: dict) -> dict:
    cid = sc.candidate_id(own)
    m = {"shoulder": ("cand", s16.SHOULDER), "exact": ("cand", own), "table": ("table", cid)}
    if own["curve"] in ("aces1", "aces2"):
        m["app_aces"] = ("table", "app_aces")       # the menu's existing ACES entry: is a new one needed at all?
    if own["curve"] == "bt2390":
        m["table_1000"] = ("table", "bt2390:1000")
        m["table_4000"] = ("table", "bt2390:4000")
    return m


def cmd_run(a) -> int:
    s16.MAPS[:] = [tuple(x.split("=", 1)) for x in a.path_map]
    OUT.mkdir(parents=True, exist_ok=True)
    done = {json.loads(l)["unit"] for l in CACHE.read_text(encoding="utf-8").splitlines() if l.strip()} if CACHE.exists() else set()
    t0 = time.time()
    with CACHE.open("a", encoding="utf-8") as f:
        for u in s16._units("val", None):
            if u["unit"] in done:
                continue
            if a.budget and time.time() - t0 > a.budget:
                print("left: run again", flush=True)
                return 3
            rec, mixed = s16.recipe_of(u)
            row = {"unit": u["unit"], "scene": u["scene"], "source": u["source"]}
            if rec is None or rec.get("path") not in CURVES:
                row["skip"] = rec.get("path") if rec else "no recipe"
                f.write(json.dumps(row) + "\n")
                continue
            own = sc.candidate_of_recipe(rec)
            row.update(curve=own["curve"], candidate=sc.candidate_id(own), mixed=mixed, frames=[])
            for sdr, hdr in u["frames"]:
                fr = s16.read_frame(sdr, hdr, u["primaries"], WIDTH)
                if fr is None:
                    continue
                codes, true = fr
                res = {}
                for name, (kind, c) in methods_for(own).items():
                    pred = sc.invert(codes, c) if kind == "cand" else apply_table(codes, c)
                    r = s16.score_pred(pred, codes, true)
                    if r is not None:
                        res[name] = r
                row["frames"].append(res)
            f.write(json.dumps(row) + "\n")
            f.flush()
    print("all val units done", flush=True)
    return 0


def _boot(rows, a: str, b: str, ev: str):
    diffs = defaultdict(list)
    for r in rows:
        for fr in r.get("frames", []):
            if a in fr and b in fr:
                diffs[r["scene"]].append(fr[b][ev] - fr[a][ev])
    if len(diffs) < 3:
        return None
    mean, lo, hi = s10.cluster_bootstrap(diffs, seed=20261205)
    return {"gain": round(mean, 3), "ci95": [round(lo, 3), round(hi, 3)], "scenes": len(diffs),
            "frames": sum(len(v) for v in diffs.values())}


def cmd_report(a) -> int:
    rows = [json.loads(l) for l in CACHE.read_text(encoding="utf-8").splitlines() if l.strip()]
    used = [r for r in rows if r.get("frames")]
    res = {"units": len(used), "by_curve": {}}
    L = ["# Row 17a design study: BT.2390, ACES 1, ACES 2 as the engine's per-channel table (val splits only)", "",
         "Gains in PU21-PSNR (dB) against the 1.5 default (shoulder), 95 % interval by bootstrap over scenes. "
         "exact = the frame's own exact inverse; table = its neutral axis per channel, as the engine's Source table "
         "would hold it; table_1000 / table_4000 = BT.2390 at one fixed master peak (one menu entry); app_aces = the menu's existing ACES entry.", ""]
    for curve in CURVES:
        cr = [r for r in used if r["curve"] == curve]
        if not cr:
            continue
        names = sorted({n for r in cr for fr in r["frames"] for n in fr} - {"shoulder"},
                       key=lambda n: ("exact", "table", "app_aces", "table_1000", "table_4000").index(n))
        res["by_curve"][curve] = {n: {ev: _boot(cr, "shoulder", n, ev) for ev in EVS} for n in names}
        sources = sorted({r["source"] for r in cr})
        L += [f"## {curve}: {len(cr)} units ({', '.join(sources)})", "", "| against the shoulder | -3 EV | +3 EV |", "|---|---|---|"]
        for n in names:
            cells = []
            for ev in EVS:
                b = res["by_curve"][curve][n][ev]
                cells.append("n/a" if not b else f"{b['gain']:+.2f} [{b['ci95'][0]:+.2f}, {b['ci95'][1]:+.2f}]")
            L.append(f"| {n} | " + " | ".join(cells) + " |")
        L.append("")
    (OUT / "menu_curves_val.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    (OUT / "menu_curves_val.md").write_text("\n".join(L), encoding="utf-8")
    print("\n".join(L))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("run", "report"))
    ap.add_argument("--path-map", action="append", default=[])
    ap.add_argument("--budget", type=float, default=0.0)
    a = ap.parse_args(argv)
    return cmd_run(a) if a.cmd == "run" else cmd_report(a)


if __name__ == "__main__":
    raise SystemExit(main())
