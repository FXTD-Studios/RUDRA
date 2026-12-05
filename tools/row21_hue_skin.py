#!/usr/bin/env python3
"""1.5 checklist rows 21 and 24 (configs/experiments/row21_hue_skin_guard_1_5.json): Step 14's frozen hue-keeping blend
(a = 0.5) with skin left as today's shoulder, scored on the real-SDR sets frozen on 5 Dec, plus flicker on the check
shots, the 03V / 04 saturation and the 09V near-white ratio shift (reported).

    python tools/row21_hue_skin.py score --shard k/n [--path-map ...] [--budget 160]   (resumes)
    python tools/row21_hue_skin.py flicker [--video D:\\video]
    python tools/row21_hue_skin.py report  -> reports/row21/gate.md / .json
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
import step9_baselines as b9  # noqa: E402
import step10_baselines as s10  # noqa: E402
import step14_highlight_colour as s14  # noqa: E402
import step20_realsdr as rs  # noqa: E402
import step10_flicker as fl  # noqa: E402

OUT = REPO / "reports" / "row21"
A = 0.5
SEED = 20261205


def skin_weight(codes: np.ndarray) -> np.ndarray:
    """1 on every skin_mask pixel (hue 0-50, saturation 0.1-0.6), down to 0 over 10 degrees / 0.05 outside it."""
    c = np.asarray(codes, np.float64)
    m, n = c.max(-1), c.min(-1)
    sat = np.where(m > 1e-6, (m - n) / np.maximum(m, 1e-6), 0.0)
    r, g, b = c[..., 0], c[..., 1], c[..., 2]
    d = np.maximum(m - n, 1e-9)
    h = np.where(m == r, ((g - b) / d) % 6, np.where(m == g, (b - r) / d + 2, (r - g) / d + 4)) * 60.0
    dh = np.where(h <= 50, np.where(h >= 0, 0.0, -h), h - 50.0)
    dh = np.minimum(dh, 360.0 - h)                               # hue wraps: 350 degrees is 10 from 0
    ds = np.where(sat < 0.1, 0.1 - sat, np.where(sat > 0.6, sat - 0.6, 0.0))
    w = (1.0 - s14.smoothstep(0.0, 10.0, dh)) * (1.0 - s14.smoothstep(0.0, 0.05, ds))
    return np.where(s14.skin_mask(c), 1.0, w)


def render_rule(codes: np.ndarray) -> np.ndarray:
    """BT.2020 nits: log2 gain = (1 - a_eff) 2 t_ch^3 + a_eff 2 t_max^3, a_eff = A (1 - w_skin)."""
    codes = np.asarray(codes, np.float64)
    disp = codes ** 2.4
    t_ch = np.clip((codes - s14.KNEE) / (1.0 - s14.KNEE), 0.0, 1.0)
    t_mx = np.clip((codes.max(-1, keepdims=True) - s14.KNEE) / (1.0 - s14.KNEE), 0.0, 1.0)
    a = (A * (1.0 - skin_weight(codes)))[..., None]
    log_g = (1.0 - a) * 2.0 * t_ch ** 3 + a * 2.0 * t_mx ** 3
    return (disp * np.exp2(log_g)) @ np.asarray(s10.M709_2020, np.float64).T * 203.0


def measure(codes, true2020, pred, k):
    p = pred * k
    m = codes.max(-1)
    hl = m > s14.KNEE
    out = {"n_hl": int(hl.sum())}
    if hl.any():
        out["de_colour"] = float(s14.delta_e_itp_colour(p[hl], true2020[hl]).mean())
        out["de"] = float(s14.delta_e_itp(p[hl], true2020[hl]).mean())
    r = b9.score(p @ b9.W2020, true2020 @ b9.W2020, m)
    out["pu_-3ev"], out["pu_+3ev"] = r["pu_-3ev"], r["pu_+3ev"]
    return out


def items():
    a = json.loads(rs.SETS["meridian"].read_text())["items"]
    b = [i for i in json.loads(rs.SETS["aom"].read_text())["items"] if i["title"] == "Sol Levante"]
    return a + b


def cmd_score(a) -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    k_, n_ = (int(v) for v in a.shard.split("/"))
    cache = OUT / f"rows_s{k_}of{n_}.jsonl"
    done = {json.loads(l)["asset_id"] for p in OUT.glob("rows_s*.jsonl") for l in p.read_text().splitlines() if l.strip()}
    t0 = time.time()
    with cache.open("a") as f:
        for i, it in enumerate(items()):
            if i % n_ != k_ or it["asset_id"] in done:
                continue
            if a.budget and time.time() - t0 > a.budget:
                print("left: run again", flush=True)
                return 3
            fr = rs.read(it)
            row = {"asset_id": it["asset_id"], "set": it["title"], "shot": f"{it['title']}:{it['shot']}"}
            if fr is None:
                row["error"] = "unreadable"
            else:
                codes, true = fr
                base = s14.render(codes, 0.0, 0.0)
                k = s10.fit(base @ b9.W2020, true @ b9.W2020, codes.max(-1))
                if k is None:
                    row["error"] = "no mid-tones"
                else:
                    rule = render_rule(codes)
                    sk = s14.skin_mask(codes)
                    below = codes.max(-1) <= s14.KNEE + 1e-9
                    row.update(shoulder=measure(codes, true, base, k), rule=measure(codes, true, rule, k),
                               skin_identical=bool(np.array_equal(rule[sk], base[sk])),
                               below_identical=bool(np.array_equal(rule[below], base[below])), n_skin=int(sk.sum()))
            f.write(json.dumps(row) + "\n")
            f.flush()
    print("part done", flush=True)
    return 0


def _sat(nits2020, codes):
    """Saturation (max-min)/max of the BT.709 display light, as the release notes' 03V / 04 measure, codes 180-250."""
    lin = np.maximum(nits2020 @ np.linalg.inv(s10.M709_2020.astype(np.float64)).T, 0.0)
    m = lin.max(-1)
    sel = (codes.max(-1) >= 180 / 255) & (codes.max(-1) <= 250 / 255) & (m > 0)
    return float(np.mean((m[sel] - lin.min(-1)[sel]) / m[sel])) if sel.any() else None


def cmd_flicker(a) -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    rows = []
    for mv in sorted(p for p in Path(a.video).iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mxf")):
        if a.only and mv.stem != a.only:
            continue
        ms, mr = fl.Meter(), fl.Meter()
        sats = {"bt1886": [], "shoulder": [], "rule": []}
        ratio = {"shoulder": [], "rule": []}
        for i, f in enumerate(fl.frames(mv, 960)):
            c = f.astype(np.float64) / 255.0
            base, rule = s14.render(c, 0.0, 0.0), render_rule(c)
            ms.add(f, base.astype(np.float32))
            mr.add(f, rule.astype(np.float32))
            if i % 8 == 0:
                plain = (c ** 2.4) @ np.asarray(s10.M709_2020, np.float64).T * 203.0
                for k, v in (("bt1886", plain), ("shoulder", base), ("rule", rule)):
                    sats[k].append(_sat(v, c))
                # row 24: neutral near-white SDR pixels; how far the master's R/G and B/G move from the SDR's display ratio
                m, n = c.max(-1), c.min(-1)
                neu = (m >= 230 / 255) & ((m - n) <= 0.03 * m)
                if neu.any():
                    d = c[neu] ** 2.4
                    for k, v in (("shoulder", base), ("rule", rule)):
                        lin = np.maximum(v[neu] @ np.linalg.inv(s10.M709_2020.astype(np.float64)).T, 1e-9)
                        rg = np.abs((lin[:, 0] / lin[:, 1]) / np.maximum(d[:, 0] / np.maximum(d[:, 1], 1e-9), 1e-9) - 1)
                        bg = np.abs((lin[:, 2] / lin[:, 1]) / np.maximum(d[:, 2] / np.maximum(d[:, 1], 1e-9), 1e-9) - 1)
                        ratio[k].append(float(np.mean(np.maximum(rg, bg) > 0.03)))
        mean = lambda v: None if not [x for x in v if x is not None] else float(np.mean([x for x in v if x is not None]))
        rows.append({"shot": mv.name, "t_shoulder": ms.p95()[0], "t_rule": mr.p95()[0],
                     "sat": {k: mean(v) for k, v in sats.items()}, "nearwhite_shift_share": {k: mean(v) for k, v in ratio.items()}})
        print(rows[-1]["shot"], rows[-1]["t_shoulder"], rows[-1]["t_rule"], flush=True)
        (OUT / f"flicker_{mv.stem}.json").write_text(json.dumps(rows[-1]))
    if not a.only:
        (OUT / "flicker.json").write_text(json.dumps(rows, indent=1))
    return 0


def _boot(rows, key, sub):
    diffs = defaultdict(list)
    for r in rows:
        if "rule" in r and sub in r["rule"] and sub in r["shoulder"]:
            diffs[r["shot"]].append(r["rule"][sub] - r["shoulder"][sub])
    m, lo, hi = s10.cluster_bootstrap(diffs, seed=SEED)
    return [round(m, 3), round(lo, 3), round(hi, 3)], len(diffs)


def cmd_report(a) -> int:
    rows = [json.loads(l) for p in sorted(OUT.glob("rows_s*.jsonl")) for l in p.read_text().splitlines() if l.strip()]
    ok = [r for r in rows if "rule" in r]
    fl_rows = [json.loads(p.read_text()) for p in sorted(OUT.glob("flicker_*.json"))]
    res = {"frames": len(ok), "errors": len(rows) - len(ok), "sets": {}}
    L = ["# Rows 21 and 24: hue-keeping shoulder with skin left alone (registration row21_hue_skin_guard_1_5)", ""]
    verdict = {}
    for name, rs_ in (("pooled", ok), *((s, [r for r in ok if r["set"] == s]) for s in sorted({r["set"] for r in ok}))):
        g = {k: _boot(rs_, k, k) for k in ("de_colour", "de", "pu_-3ev", "pu_+3ev")}
        res["sets"][name] = {k: {"diff_ci": v[0], "shots": v[1]} for k, v in g.items()}
        L += [f"## {name}: {len(rs_)} frames, {g['de_colour'][1]} shots", "", "| measure (rule minus shoulder) | mean [95 %] |", "|---|---|"]
        L += [f"| {k} | {v[0][0]:+.3f} [{v[0][1]:+.3f}, {v[0][2]:+.3f}] |" for k, v in g.items()]
        L.append("")
        if name == "pooled":
            verdict = {"(1) colour dE upper < 0": g["de_colour"][0][2] < 0, "(2) PU -3 lower > -0.10": g["pu_-3ev"][0][1] > -0.1,
                       "(2) PU +3 lower > -0.10": g["pu_+3ev"][0][1] > -0.1,
                       "(3) skin identical": all(r["skin_identical"] for r in ok), "(4) below knee identical": all(r["below_identical"] for r in ok)}
    if fl_rows:
        worst = max((r["t_rule"] or 0) - (r["t_shoulder"] or 0) for r in fl_rows)
        verdict["(5) flicker no more than +0.01 on every shot"] = worst <= 0.01
        L += ["## Check shots", "", "| shot | T shoulder | T rule | saturation 180-250: BT.1886 / shoulder / rule | 09V-style near-white shift share: shoulder / rule |",
              "|---|---|---|---|---|"]
        f3 = lambda v: "-" if v is None else f"{v:.3f}"
        for r in fl_rows:
            s = r["sat"]; n = r["nearwhite_shift_share"]
            L.append(f"| {r['shot']} | {f3(r['t_shoulder'])} | {f3(r['t_rule'])} | {f3(s['bt1886'])} / {f3(s['shoulder'])} / {f3(s['rule'])} | {f3(n['shoulder'])} / {f3(n['rule'])} |")
        L.append("")
    L += ["## Gate", ""] + [f"- {k}: {'PASS' if v else 'FAIL'}" for k, v in verdict.items()]
    L.append(f"\n**{'PASS' if verdict and all(verdict.values()) else 'FAIL'}**")
    res["verdict"] = verdict
    (OUT / "gate.json").write_text(json.dumps(res, indent=1))
    (OUT / "gate.md").write_text("\n".join(L) + "\n")
    print("\n".join(L))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("score", "flicker", "report"))
    ap.add_argument("--shard", default="0/1")
    ap.add_argument("--budget", type=float, default=0.0)
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--only", default="")
    ap.add_argument("--path-map", action="append", default=[])
    a = ap.parse_args(argv)
    rs.s16.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    return {"score": cmd_score, "flicker": cmd_flicker, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
