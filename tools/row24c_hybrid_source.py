#!/usr/bin/env python3
"""1.5 checklist row 24a, second registration (configs/experiments/row24c_hybrid_source_1_5.json, 6 Dec 2026): a hybrid
Source, the BT.1886 shoulder up to its knee (code 165) and Reinhard's roll-off above it, against the shoulder (the 1.5
default) on the real-SDR sets. Row 24a found Reinhard better in the highlights (-3 EV) and not in the mid-tones and
shadows (+3 EV); the hybrid keeps the shoulder where it won and takes Reinhard where it won. Nothing tuned: the knee is
the shoulder's own, Reinhard is the menu's own (tools/step20_realsdr.MENU).

    python tools/row24c_hybrid_source.py score --set meridian --shard k/n [--budget 160]   (resumes)
    python tools/row24c_hybrid_source.py score --set aom --shard k/n
    python tools/row24c_hybrid_source.py score --set dev --shard k/n                      (reported only)
    python tools/row24c_hybrid_source.py flicker [--video D:\\video]
    python tools/row24c_hybrid_source.py report  -> reports/row24c/gate.md / .json
"""
from __future__ import annotations

import argparse
import json
import sys
import time
from collections import defaultdict
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO))
import step10_baselines as s10  # noqa: E402
import step10_flicker as fl  # noqa: E402
import step14_highlight_colour as s14  # noqa: E402
import step16_source_curve as s16  # noqa: E402
import step20_realsdr as rs  # noqa: E402

OUT = REPO / "reports" / "row24c"
SEED = 20261206
KNEE = s14.KNEE   # 165 / 255, the shoulder's knee


def hybrid(codes: np.ndarray) -> np.ndarray:
    """The shoulder's inverse up to the knee; above it, the shoulder's value at the knee times Reinhard's own rise from
    the knee (continuous at the knee, per channel as every menu entry)."""
    c = np.clip(np.asarray(codes, np.float32), 0.0, 1.0)
    s = rs.predict(c, rs.MENU["bt1886_shoulder"]).astype(np.float64)
    r = rs.predict(c, rs.MENU["reinhard"]).astype(np.float64)
    k = np.full((1, 1, 3), KNEE, np.float32)
    s_k = float(rs.predict(k, rs.MENU["bt1886_shoulder"])[0, 0, 0])
    r_k = float(rs.predict(k, rs.MENU["reinhard"])[0, 0, 0])
    return np.where(c <= KNEE, s, s_k * r / max(r_k, 1e-12)).astype(np.float32)


def cmd_score(a) -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    items = json.loads(rs.SETS[a.set].read_text(encoding="utf-8"))["items"]
    # the frozen sets already hold the frames step20_realsdr scores (dev: every 3rd frame, at freezing)
    k_, n_ = (int(v) for v in a.shard.split("/"))
    cache = OUT / f"rows_{a.set}_s{k_}of{n_}.jsonl"
    done = {json.loads(l)["asset_id"] for p in OUT.glob(f"rows_{a.set}_s*.jsonl") for l in p.read_text().splitlines() if l.strip()}
    t0 = time.time()
    with cache.open("a") as f:
        for i, it in enumerate(items):
            if i % n_ != k_ or it["asset_id"] in done:
                continue
            if a.budget and time.time() - t0 > a.budget:
                print("left: run again", flush=True)
                return 3
            fr = rs.read(it)
            row = {"asset_id": it["asset_id"], "set": a.set, "title": it["title"], "shot": f"{it['title']}:{it['shot']}"}
            if fr is None:
                row["error"] = "unreadable"
            else:
                codes, true = fr
                sh = s16.score_pred(rs.predict(codes, rs.MENU["bt1886_shoulder"]), codes, true)
                hy = s16.score_pred(hybrid(codes), codes, true)
                if sh is None or hy is None:
                    row["error"] = "no mid-tones"
                else:
                    row.update(shoulder=sh, hybrid=hy)
            f.write(json.dumps(row) + "\n")
            f.flush()
    print("part done", flush=True)
    return 0


def cmd_flicker(a) -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    for mv in sorted(p for p in Path(a.video).iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mxf")):
        if (OUT / f"flicker_{mv.stem}.json").exists():
            continue
        ms, mh = fl.Meter(), fl.Meter()
        for f in fl.frames(mv, 960):
            c = f.astype(np.float32) / 255.0
            to2020 = lambda v: (v.astype(np.float64) @ np.asarray(s10.M709_2020, np.float64).T * 203.0).astype(np.float32)
            ms.add(f, to2020(rs.predict(c, rs.MENU["bt1886_shoulder"])))
            mh.add(f, to2020(hybrid(c)))
        row = {"shot": mv.name, "t_shoulder": ms.p95()[0], "t_hybrid": mh.p95()[0]}
        (OUT / f"flicker_{mv.stem}.json").write_text(json.dumps(row))
        print(row, flush=True)
    return 0


def _boot(rows, ev):
    diffs = defaultdict(list)
    for r in rows:
        if "hybrid" in r:
            diffs[r["shot"]].append(r["hybrid"][ev] - r["shoulder"][ev])
    if len(diffs) < 3:
        return None
    m, lo, hi = s10.cluster_bootstrap(diffs, seed=SEED)
    return {"gain": round(m, 3), "ci95": [round(lo, 3), round(hi, 3)], "shots": len(diffs),
            "frames": sum(len(v) for v in diffs.values())}


def cmd_report(a) -> int:
    rows = [json.loads(l) for p in sorted(OUT.glob("rows_*.jsonl")) for l in p.read_text().splitlines() if l.strip()]
    flk = [json.loads(p.read_text()) for p in sorted(OUT.glob("flicker_*.json"))]
    res = {"sets": {}}
    fmt = lambda b: "n/a" if not b else f"{b['gain']:+.2f} [{b['ci95'][0]:+.2f}, {b['ci95'][1]:+.2f}] ({b['shots']} shots)"
    L = ["# Row 24a again: hybrid Source (BT.1886 shoulder below the knee, Reinhard above) against the shoulder", "",
         "Registration: configs/experiments/row24c_hybrid_source_1_5.json. Scorer as row 24a (luminance PU21-PSNR after one "
         "mid-tone exposure fit), 95 % interval by bootstrap over shots.", "",
         "| set | frames | -3 EV hybrid minus shoulder | +3 EV |", "|---|---:|---|---|"]
    for s in ("meridian", "aom", "dev"):
        rs_ = [r for r in rows if r.get("set") == s and "hybrid" in r]
        if not rs_:
            continue
        g = {ev: _boot(rs_, ev) for ev in rs.EVS}
        res["sets"][s] = {"frames": len(rs_), **g}
        L.append(f"| {s}{' (reported)' if s == 'dev' else ''} | {len(rs_)} | {fmt(g['pu_-3ev'])} | {fmt(g['pu_+3ev'])} |")
    v = {}
    m, ao = res["sets"].get("meridian"), res["sets"].get("aom")
    if m and m["pu_-3ev"] and m["pu_+3ev"]:
        v["(1) Meridian encode: -3 EV lower end above 0"] = m["pu_-3ev"]["ci95"][0] > 0
        v["(1) Meridian encode: +3 EV lower end above -0.10"] = m["pu_+3ev"]["ci95"][0] > -0.10
    if ao and ao["pu_-3ev"] and ao["pu_+3ev"]:
        v["(2) aom: both lower ends above -0.10"] = ao["pu_-3ev"]["ci95"][0] > -0.10 and ao["pu_+3ev"]["ci95"][0] > -0.10
    if flk:
        L += ["", "| check shot | T shoulder | T hybrid |", "|---|---:|---:|"]
        L += [f"| {r['shot']} | {r['t_shoulder']:.3f} | {r['t_hybrid']:.3f} |" for r in flk]
        v["(3) flicker: no shot up more than 0.01 stop"] = all((r["t_hybrid"] or 0) - (r["t_shoulder"] or 0) <= 0.01 for r in flk)
    L += ["", "## Gate", ""] + [f"- {k}: {'PASS' if ok else 'FAIL'}" for k, ok in v.items()]
    complete = len(v) == 4
    L.append(f"\n**{'PASS' if complete and all(v.values()) else ('FAIL' if complete else 'NOT COMPLETE')}** "
             "(a pass is evidence for Ahmed's decision on the default, not the change itself)")
    res["verdict"] = v
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "gate.json").write_text(json.dumps(res, indent=1))
    (OUT / "gate.md").write_text("\n".join(L) + "\n")
    print("\n".join(L))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("score", "flicker", "report"))
    ap.add_argument("--set", choices=("meridian", "aom", "dev"), default="meridian")
    ap.add_argument("--shard", default="0/1")
    ap.add_argument("--budget", type=float, default=0.0)
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--path-map", action="append", default=[])
    a = ap.parse_args(argv)
    rs.s16.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]   # as step20_realsdr: FROM=TO
    return {"score": cmd_score, "flicker": cmd_flicker, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
