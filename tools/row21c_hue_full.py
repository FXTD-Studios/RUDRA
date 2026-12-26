#!/usr/bin/env python3
"""1.5.2 row 21c (configs/experiments/row21c_hue_full_1_5_2.json, registered and passed 26 Dec 2026): the BT.1886 shoulder
with the SDR's own hue kept in full, skin range included. Every pixel above code 165 takes the OKLab hue of plain
BT.1886 and its colour strength plus a quarter of what the shoulder adds, at the shoulder's own luminance. Row 21b (1.5.0
and 1.5.1) went half of the way and left hue 0-50 degrees alone, so sunsets, sand and fire still turned pink; and only the
viewer had it: the master's colour carry put the shoulder's own hue back into every exported file (fixed in 1.5.2).

    python tools/row21c_hue_full.py score --shard k/n [--path-map G:\\=/mnt/g/] [--budget 160]   (resumes)
    python tools/row21c_hue_full.py motion [--video D:\\video]
    python tools/row21c_hue_full.py report  -> reports/row21c/gate.md / .json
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
import row21b_hue_lum as r21b  # noqa: E402
import step9_baselines as b9  # noqa: E402
import step10_baselines as s10  # noqa: E402
import step10_flicker as fl  # noqa: E402
import step14_highlight_colour as s14  # noqa: E402
import step20_realsdr as rs  # noqa: E402

OUT = REPO / "reports" / "row21c"
SEED = 20261226
EXTRA = 0.25
CHECK_SHOTS = ("01V", "02V", "03V", "04V", "07V", "09V", "Porch", "fire", "testwindow", "water")
M1 = np.array([[.4122214708, .5363325363, .0514459929], [.2119034982, .6806995451, .1073969566],
               [.0883024619, .2817188376, .6299787005]])
M2 = np.array([[.2104542553, .7936177850, -.0040720468], [1.9779984951, -2.4285922050, .4505937099],
               [.0259040371, .7827717662, -.8086757660]])
I1, I2 = np.linalg.inv(M1), np.linalg.inv(M2)
T = np.asarray(s10.M709_2020, np.float64)
W = np.asarray(b9.W2020, np.float64)


def rule(codes: np.ndarray, base: np.ndarray | None = None) -> np.ndarray:
    """SDR video codes (H, W, 3) 0..1 -> BT.2020 nits. base: the shoulder, s14.render(codes, 0, 0)."""
    codes = np.asarray(codes, np.float64)
    base = s14.render(codes, 0.0, 0.0) if base is None else base
    out = base.copy()
    z = codes.max(-1) > s14.KNEE + 1e-9
    if not z.any():
        return out
    c = codes[z]
    plain = c ** 2.4
    lifted = plain * np.exp2(2.0 * np.clip((c - s14.KNEE) / (1.0 - s14.KNEE), 0.0, 1.0) ** 3)
    wy = W @ T
    y = lifted @ wy
    p = np.cbrt((plain * (y / np.maximum(plain @ wy, 1e-12))[:, None]) @ M1.T) @ M2.T
    q = np.cbrt(lifted @ M1.T) @ M2.T
    cp, cq = np.hypot(p[:, 1], p[:, 2]), np.hypot(q[:, 1], q[:, 2])
    p[:, 1:] *= ((cp + EXTRA * np.maximum(cq - cp, 0.0)) / np.maximum(cp, 1e-9))[:, None]
    rgb = np.maximum((p @ I2.T) ** 3 @ I1.T, 0.0) @ T.T * 203.0
    out[z] = rgb * ((base[z] @ W) / np.maximum(rgb @ W, 1e-12))[:, None]
    return out


def measure(codes, true, pred, k) -> dict:
    m = r21.measure(codes, true, pred, k)
    sk = (codes.max(-1) > s14.KNEE) & s14.skin_mask(codes)
    m["n_skin"] = int(sk.sum())
    if sk.sum() >= 50:
        m["de_skin"] = float(s14.delta_e_itp_colour(pred[sk] * k, true[sk]).mean())
    return m


def cmd_score(a) -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    k_, n_ = (int(v) for v in a.shard.split("/"))
    items = json.loads(rs.SETS["dev"].read_text(encoding="utf-8"))["items"]
    done = {json.loads(l)["asset_id"] for p in OUT.glob("rows_*.jsonl") for l in p.read_text().splitlines() if l.strip()}
    t0 = time.time()
    with (OUT / f"rows_dev_{k_}of{n_}.jsonl").open("a") as f:
        for i, it in enumerate(items):
            if i % n_ != k_ or it["asset_id"] in done:
                continue
            if a.budget and time.time() - t0 > a.budget:
                print("left: run again", flush=True)
                return 3
            fr = rs.read(it)
            row = {"asset_id": it["asset_id"], "title": it["title"], "shot": f"{it['title']}:{it['shot']}"}
            if fr is None:
                row["error"] = "unreadable"
            else:
                codes, true = np.asarray(fr[0], np.float64), fr[1]
                base = s14.render(codes, 0.0, 0.0)
                k = s10.fit(base @ b9.W2020, true @ b9.W2020, codes.max(-1))
                if k is None:
                    row["error"] = "no mid-tones"
                else:
                    now, new = r21b.render_v2(codes, base), rule(codes, base)
                    low = codes.max(-1) <= s14.KNEE + 1e-9
                    row.update(now=measure(codes, true, now, k), e=measure(codes, true, new, k),
                               sh=measure(codes, true, base, k),
                               below=bool(np.allclose(new[low], now[low], rtol=1e-6, atol=1e-9)))
            f.write(json.dumps(row) + "\n")
            f.flush()
    print("part done", flush=True)
    return 0


def cmd_motion(a) -> int:
    """Brightness flicker (step10_flicker.Meter) and colour flicker: ICtCp colour steps of still pixels above code 165."""
    OUT.mkdir(parents=True, exist_ok=True)
    bins = np.linspace(0.0, 60.0, 6001)
    for stem in CHECK_SHOTS:
        out = OUT / f"motion_{stem}.json"
        if out.exists():
            continue
        meters = {k: fl.Meter() for k in ("now", "e")}
        hist = {k: np.zeros(len(bins) - 1, np.int64) for k in meters}
        prev = None
        for f in fl.frames(Path(a.video) / f"{stem}.mp4", 640):
            c = f / 255.0
            base = s14.render(c, 0.0, 0.0)
            pred = {"now": r21b.render_v2(c, base), "e": rule(c, base)}
            itp = {k: s14.ictcp(v) for k, v in pred.items()}
            for k, v in pred.items():
                meters[k].add(f, v.astype(np.float32))
                if prev is not None:
                    still = (f.max(-1) > 165) & (np.abs(f.astype(int) - prev[0]).max(-1) <= 2)
                    d = itp[k][still] - prev[1][k][still]
                    step = 720.0 * np.sqrt((0.5 * d[:, 1]) ** 2 + d[:, 2] ** 2)
                    hist[k] += np.histogram(np.minimum(step, 59.99), bins)[0]
            prev = (f.astype(int), itp)
        p95 = {k: float(bins[np.searchsorted(np.cumsum(h), 0.95 * h.sum()) + 1]) if h.sum() else None for k, h in hist.items()}
        row = {"shot": stem, "T_now": meters["now"].p95()[0], "T_e": meters["e"].p95()[0], "C_now": p95["now"], "C_e": p95["e"]}
        out.write_text(json.dumps(row))
        print(row, flush=True)
    return 0


def _boot(rows, key, old="now"):
    d = defaultdict(list)
    for r in rows:
        if key in r["e"] and key in r[old]:
            d[r["shot"]].append(r["e"][key] - r[old][key])
    if len(d) < 3:
        return None
    return {"diff_ci": [round(v, 3) for v in s10.cluster_bootstrap(d, seed=SEED)], "shots": len(d),
            "shots_better": sum(sum(v) / len(v) < 0 for v in d.values())}


def cmd_report(a) -> int:
    rows = [json.loads(l) for p in sorted(OUT.glob("rows_*.jsonl")) for l in p.read_text().splitlines() if l.strip()]
    ok = [r for r in rows if "e" in r]
    mot = [json.loads(p.read_text()) for p in sorted(OUT.glob("motion_*.json"))]
    res = {"frames": len(rows), "scored": len(ok), "titles": {}}
    for t in ["all"] + sorted({r["title"] for r in ok}):
        q = [r for r in ok if t in ("all", r["title"])]
        res["titles"][t] = {k: _boot(q, k) for k in ("de_colour", "de_skin", "de")}
    # What 1.5.1 exported: its colour carry put the shoulder's own hue back, so its files are the shoulder alone.
    res["against_1_5_1_exports"] = {k: _boot(ok, k, "sh") for k in ("de_colour", "de_skin", "de")}
    res["pu_max_abs_diff_db"] = max(abs(r["e"][k] - r["now"][k]) for r in ok for k in ("pu_-3ev", "pu_+3ev"))
    g = res["titles"]["all"]
    v = {"(1) bright areas, colour-only dE ITP: upper end below 0": g["de_colour"]["diff_ci"][2] < 0,
         "(2) bright skin-range pixels, colour-only dE ITP: upper end below +0.5": g["de_skin"]["diff_ci"][2] < 0.5,
         "(3) PU21 at -3 and +3 EV: no frame differs by 0.01 dB or more": res["pu_max_abs_diff_db"] < 0.01,
         "(4) at or below the knee identical": all(r["below"] for r in ok),
         "(5) no check shot flickers more": len(mot) == len(CHECK_SHOTS) and all(
             (m["T_e"] or 0) - (m["T_now"] or 0) <= 0.01 and (m["C_e"] or 0) <= 1.05 * (m["C_now"] or 0) for m in mot)}
    res["motion"], res["verdict"] = mot, v
    L = ["# Row 21c: the SDR's hue kept in full (registration row21c_hue_full_1_5_2)", "",
         f"{len(ok)} of {len(rows)} frames scored. The new rule minus 1.5.1's (row 21b), lower is better, 95 % by shot.", "",
         "| title | measure | difference | shots better |", "|---|---|---|---|"]
    for t, m in res["titles"].items():
        L += [f"| {t} | {k} | {x['diff_ci'][0]:+.2f} [{x['diff_ci'][1]:+.2f}, {x['diff_ci'][2]:+.2f}] | {x['shots_better']}/{x['shots']} |"
              for k, x in m.items() if x]
    L += ["", "Against 1.5.1's exported files (the shoulder alone):", "", "| measure | difference | shots better |", "|---|---|---|"]
    L += [f"| {k} | {x['diff_ci'][0]:+.2f} [{x['diff_ci'][1]:+.2f}, {x['diff_ci'][2]:+.2f}] | {x['shots_better']}/{x['shots']} |"
          for k, x in res["against_1_5_1_exports"].items() if x]
    L += ["", "| check shot | brightness flicker 1.5.1 | new | colour flicker 1.5.1 | new |", "|---|---:|---:|---:|---:|"]
    L += [f"| {m['shot'].removesuffix('.mp4')} | {m['T_now']:.3f} | {m['T_e']:.3f} | {m['C_now']:.2f} | {m['C_e']:.2f} |" for m in mot]
    L += ["", "## Gate", ""] + [f"- {k}: {'PASS' if x else 'FAIL'}" for k, x in v.items()] + ["", f"**{'PASS' if all(v.values()) else 'FAIL'}**"]
    (OUT / "gate.json").write_text(json.dumps(res, indent=1) + "\n")
    (OUT / "gate.md").write_text("\n".join(L) + "\n")
    print("\n".join(L))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("score", "motion", "report"))
    ap.add_argument("--shard", default="0/1")
    ap.add_argument("--budget", type=float, default=0.0)
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--path-map", action="append", default=[])
    a = ap.parse_args(argv)
    rs.s16.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    return {"score": cmd_score, "motion": cmd_motion, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
