#!/usr/bin/env python3
"""1.5 checklist row 21, second registration (configs/experiments/row21b_hue_lum_match_1_5.json, 6 Dec 2026): row 21's
hue-keeping shoulder with skin left alone, with each pixel's luminance set back to the shoulder's, so brightness is the
1.5 default's exactly and only colour changes. Scored on the real-SDR development titles (Nocturne, Sparks, Cosmos
Laundromat; never scored for this rule's colour), Meridian's encode and Sol Levante reported beside them.

    python tools/row21b_hue_lum.py score --set dev --shard k/n [--budget 160]   (resumes; the gate's set)
    python tools/row21b_hue_lum.py score --set meridian --shard k/n            (reported)
    python tools/row21b_hue_lum.py flicker [--video D:\\video]
    python tools/row21b_hue_lum.py report  -> reports/row21b/gate.md / .json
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
import row21_hue_skin as r21  # noqa: E402
import step9_baselines as b9  # noqa: E402
import step10_baselines as s10  # noqa: E402
import step10_flicker as fl  # noqa: E402
import step14_highlight_colour as s14  # noqa: E402
import step20_realsdr as rs  # noqa: E402

OUT = REPO / "reports" / "row21b"
SEED = 20261206


def render_v2(codes: np.ndarray, base: np.ndarray | None = None) -> np.ndarray:
    """Row 21's rule, each pixel scaled so its BT.2020 luminance is the shoulder's (its chromaticity is the rule's)."""
    base = s14.render(codes, 0.0, 0.0) if base is None else base
    rule = r21.render_rule(codes)
    yb, yr = base @ b9.W2020, rule @ b9.W2020
    scale = np.where(yr > 1e-9, yb / np.maximum(yr, 1e-9), 1.0)
    return rule * scale[..., None]


def items(which: str) -> list:
    if which == "meridian":   # row 21's own sets, reported
        return r21.items()
    return json.loads(rs.SETS["dev"].read_text(encoding="utf-8"))["items"]


def cmd_score(a) -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    k_, n_ = (int(v) for v in a.shard.split("/"))
    cache = OUT / f"rows_{a.set}_s{k_}of{n_}.jsonl"
    done = {json.loads(l)["asset_id"] for p in OUT.glob(f"rows_{a.set}_s*.jsonl") for l in p.read_text().splitlines() if l.strip()}
    t0 = time.time()
    with cache.open("a") as f:
        for i, it in enumerate(items(a.set)):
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
                base = s14.render(codes, 0.0, 0.0)
                k = s10.fit(base @ b9.W2020, true @ b9.W2020, codes.max(-1))
                if k is None:
                    row["error"] = "no mid-tones"
                else:
                    v2 = render_v2(codes, base)
                    sk = s14.skin_mask(codes)
                    below = codes.max(-1) <= s14.KNEE + 1e-9
                    row.update(shoulder=r21.measure(codes, true, base, k), rule=r21.measure(codes, true, v2, k),
                               skin_identical=bool(np.allclose(v2[sk], base[sk], rtol=1e-6, atol=1e-9)),
                               below_identical=bool(np.allclose(v2[below], base[below], rtol=1e-6, atol=1e-9)),
                               lum_max_rel=float(np.max(np.abs(v2 @ b9.W2020 - base @ b9.W2020) / np.maximum(base @ b9.W2020, 1e-9))))
            f.write(json.dumps(row) + "\n")
            f.flush()
    print("part done", flush=True)
    return 0


def cmd_flicker(a) -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    for mv in sorted(p for p in Path(a.video).iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mxf")):
        if (OUT / f"flicker_{mv.stem}.json").exists():
            continue
        ms, mr = fl.Meter(), fl.Meter()
        for f in fl.frames(mv, 960):
            c = f.astype(np.float64) / 255.0
            base = s14.render(c, 0.0, 0.0)
            ms.add(f, base.astype(np.float32))
            mr.add(f, render_v2(c, base).astype(np.float32))
        row = {"shot": mv.name, "t_shoulder": ms.p95()[0], "t_rule": mr.p95()[0]}
        (OUT / f"flicker_{mv.stem}.json").write_text(json.dumps(row))
        print(row, flush=True)
    return 0


def _boot(rows, sub):
    diffs = defaultdict(list)
    for r in rows:
        if "rule" in r and sub in r["rule"] and sub in r["shoulder"]:
            diffs[r["shot"]].append(r["rule"][sub] - r["shoulder"][sub])
    if len(diffs) < 3:
        return None
    m, lo, hi = s10.cluster_bootstrap(diffs, seed=SEED)
    return [round(m, 3), round(lo, 3), round(hi, 3)], len(diffs)


def cmd_report(a) -> int:
    rows = [json.loads(l) for p in sorted(OUT.glob("rows_*.jsonl")) for l in p.read_text().splitlines() if l.strip()]
    flk = [json.loads(p.read_text()) for p in sorted(OUT.glob("flicker_*.json"))]
    res, v = {"sets": {}}, {}
    L = ["# Row 21 again: hue kept, luminance the shoulder's (registration row21b_hue_lum_match_1_5)", ""]
    for s in ("dev", "meridian"):
        ok = [r for r in rows if r.get("set") == s and "rule" in r]
        if not ok:
            continue
        g = {k: _boot(ok, k) for k in ("de_colour", "de", "pu_-3ev", "pu_+3ev")}
        pu_max = max(max(abs(r["rule"][e] - r["shoulder"][e]) for e in ("pu_-3ev", "pu_+3ev")) for r in ok)
        res["sets"][s] = {"frames": len(ok), "pu_max_abs_diff_db": pu_max, **{k: (x and {"diff_ci": x[0], "shots": x[1]}) for k, x in g.items()}}
        L += [f"## {s}{' (the gate)' if s == 'dev' else ' (reported: Meridian encode + Sol Levante)'}: {len(ok)} frames", "",
              "| measure (rule minus shoulder) | mean [95 %] |", "|---|---|"]
        L += [f"| {k} | {x[0][0]:+.3f} [{x[0][1]:+.3f}, {x[0][2]:+.3f}] ({x[1]} shots) |" for k, x in g.items() if x]
        L += [f"| largest PU21 difference on any frame | {pu_max:.4f} dB |", ""]
        if s == "dev" and g["de_colour"]:
            v["(1) colour-only dE ITP: upper end below 0"] = g["de_colour"][0][2] < 0
            v["(2) PU21 at -3 and +3 EV: no frame differs by 0.01 dB or more"] = pu_max < 0.01
            v["(3) skin identical"] = all(r["skin_identical"] for r in ok)
            v["(4) below the knee identical"] = all(r["below_identical"] for r in ok)
    if flk:
        L += ["## Check shots", "", "| shot | T shoulder | T rule |", "|---|---:|---:|"]
        L += [f"| {r['shot']} | {r['t_shoulder']:.3f} | {r['t_rule']:.3f} |" for r in flk]
        v["(5) flicker: no shot up more than 0.01 stop"] = all((r["t_rule"] or 0) - (r["t_shoulder"] or 0) <= 0.01 for r in flk)
        L.append("")
    complete = len(v) == 5
    L += ["## Gate", ""] + [f"- {k}: {'PASS' if ok else 'FAIL'}" for k, ok in v.items()]
    L.append(f"\n**{'PASS' if complete and all(v.values()) else ('FAIL' if complete else 'NOT COMPLETE')}**")
    res["verdict"] = v
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "gate.json").write_text(json.dumps(res, indent=1))
    (OUT / "gate.md").write_text("\n".join(L) + "\n")
    print("\n".join(L))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("score", "flicker", "report"))
    ap.add_argument("--set", choices=("dev", "meridian"), default="dev")
    ap.add_argument("--shard", default="0/1")
    ap.add_argument("--budget", type=float, default=0.0)
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--path-map", action="append", default=[])
    a = ap.parse_args(argv)
    rs.s16.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    return {"score": cmd_score, "flicker": cmd_flicker, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
