#!/usr/bin/env python3
"""1.5 Step 20 (docs/PLAN_1_5.md Part M): how much of the error on the held-out set is the SDR's curve.

Every frozen frame of configs/compare_set_step10.json (Meridian, gated in Steps 10-17, and the camera moves) was
rendered from its HDR through one recorded recipe (its meta json `sdr_render`: aces1, aces2, bt2390, hable, reinhard,
agx, clip, camera_log, with their parameters). Each frame is scored four ways, with Step 9/10/16's scorer
(luminance PU21-PSNR at -3 and +3 EV after one exposure fitted on codes 40-110; tools/step16_source_curve.score_pred):

  shoulder   the 1.5 default (BT.1886 shoulder)
  bt1886     plain BT.1886
  app        the inverse the app's Source menu offers for that curve family, at the app's own parameter
             (hable 11.2, reinhard 11.2, agx 1, camera_log 1, clip = BT.1886); none for aces1 / aces2 / bt2390,
             which the menu cannot undo (step16 result_2026_12_02 follow_up)
  oracle     the frame's own exact inverse (tools/step16_curves.invert of its recipe, true parameters)

The gap shoulder -> oracle is what knowing the curve is worth; oracle's own error is what is left for a model
(the clipped highlights, the grade, the codec damage). Nothing is tuned: no threshold, rule or model is chosen on
these frames, so they stay held out. Measurement only, not a gate.

    python tools/step20_curve_aware.py score [--path-map G:\\=/mnt/g/] [--budget 160]   (resumes)
    python tools/step20_curve_aware.py report     -> reports/step20/curve_aware.md / .json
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
import step16_curves as sc  # noqa: E402
import step16_source_curve as s16  # noqa: E402

SET = REPO / "configs" / "compare_set_step10.json"
OUT = REPO / "reports" / "step20"
CACHE = OUT / "curve_aware_rows.jsonl"
WIDTH = 960
APP = {"hable": 11.2, "reinhard": 11.2, "agx": 1.0, "camera_log": 1.0}      # the Source menu's parameters
METHODS = ("shoulder", "bt1886", "app", "oracle")
EVS = ("pu_-3ev", "pu_+3ev")                # the shared scorer (step16 score_pred) gives these two


def meta_path(it: dict) -> str:
    if it.get("metadata_path"):
        return it["metadata_path"]
    sdr = it["sdr_path"]          # keep its own separators: the G:\\ path map matches on them
    for a, b in (("\\sdr\\", "\\meta\\"), ("/sdr/", "/meta/")):
        if a in sdr:
            return sdr.replace(a, b).rsplit(".", 1)[0] + ".json"
    raise FileNotFoundError(f"no meta folder beside {sdr}")


def app_candidate(own: dict) -> dict | None:
    """The app's Source-menu inverse for this curve family, or None where the menu has none."""
    c = own["curve"]
    if c == "clip":
        return {"curve": "bt1886", "param": None, "oetf": "bt1886"}
    if c in APP:
        return {"curve": c, "param": APP[c], "oetf": own.get("oetf", "bt1886")}
    return None


def score_frame(codes: np.ndarray, true: np.ndarray, own: dict) -> dict:
    cands = {"shoulder": s16.SHOULDER, "bt1886": {"curve": "bt1886", "param": None, "oetf": "bt1886"},
             "app": app_candidate(own), "oracle": own}
    out = {}
    for name, cand in cands.items():
        if cand is None:
            continue
        r = s16.score_pred(sc.invert(codes, cand), codes, true)
        if r is not None:
            out[name] = r
    return out


def cmd_score(a) -> int:
    s16.MAPS[:] = b9.parse_maps(a.path_map) if hasattr(b9, "parse_maps") else [tuple(m.split("=", 1)) for m in a.path_map]
    OUT.mkdir(parents=True, exist_ok=True)
    done = {json.loads(l)["asset_id"] for l in CACHE.read_text(encoding="utf-8").splitlines() if l.strip()} if CACHE.exists() else set()
    items = [it for it in json.loads(SET.read_text(encoding="utf-8"))["items"] if it["asset_id"] not in done]
    t0, n = time.time(), 0
    with CACHE.open("a", encoding="utf-8") as f:
        for it in items:
            if a.budget and time.time() - t0 > a.budget:
                print(f"left: {len(items) - n} frames; run again", flush=True)
                return 3
            row = {"asset_id": it["asset_id"], "kind": it["kind"], "shot": it["shot"]}
            try:
                recipe = json.loads(Path(s16.P(meta_path(it))).read_text(encoding="utf-8"))["sdr_render"]
                own = sc.candidate_of_recipe(recipe)
                row.update(curve=own["curve"], candidate=sc.candidate_id(own))
                fr = s16.read_frame(it["sdr_path"], it["hdr_path"], "2020" if it["kind"] == "meridian" else "709", WIDTH)
                if fr is None:
                    row["error"] = "unreadable"
                else:
                    row["methods"] = score_frame(fr[0], fr[1], own)
            except Exception as e:          # recorded, so the report says which frames and why
                row["error"] = f"{type(e).__name__}: {e}"
            f.write(json.dumps(row) + "\n")
            f.flush()
            n += 1
    print(f"all {len(done) + n} frames scored", flush=True)
    return 0


def _boot(rows, a: str, b: str, ev: str):
    diffs = defaultdict(list)
    for r in rows:
        m = r.get("methods", {})
        if a in m and b in m and np.isfinite(m[a][ev]) and np.isfinite(m[b][ev]):
            diffs[r["shot"]].append(m[b][ev] - m[a][ev])
    if len(diffs) < 3:
        return None
    mean, lo, hi = s10.cluster_bootstrap(diffs, seed=20261205)
    return {"gain": round(mean, 3), "ci95": [round(lo, 3), round(hi, 3)], "frames": sum(len(v) for v in diffs.values()),
            "shots": len(diffs)}


def summarise(rows: list[dict]) -> dict:
    res = {"frames": len(rows), "errors": [r for r in rows if "error" in r], "sets": {}}
    for kind in ("meridian", "moves"):
        rs = [r for r in rows if r["kind"] == kind and "methods" in r]
        by_curve = defaultdict(list)
        for r in rs:
            by_curve[r["curve"]].append(r)
        table = {}
        for curve, cr in sorted(by_curve.items(), key=lambda x: -len(x[1])):
            means = {m: {ev: round(float(np.mean([r["methods"][m][ev] for r in cr if m in r["methods"]])), 2)
                         for ev in EVS} for m in METHODS if any(m in r["methods"] for r in cr)}
            table[curve] = {"frames": len(cr), "shots": len({r["shot"] for r in cr}), "mean": means,
                            "in_app_menu": any("app" in r["methods"] for r in cr)}
        res["sets"][kind] = {
            "frames": len(rs), "shots": len({r["shot"] for r in rs}), "by_curve": table,
            "oracle_vs_shoulder": {ev: _boot(rs, "shoulder", "oracle", ev) for ev in EVS},
            "app_vs_shoulder": {ev: _boot(rs, "shoulder", "app", ev) for ev in EVS},
            "bt1886_vs_shoulder": {ev: _boot(rs, "shoulder", "bt1886", ev) for ev in EVS},
            "share_in_app_menu": round(sum(1 for r in rs if "app" in r["methods"]) / max(1, len(rs)), 3),
        }
    return res


def fmt(b):
    return "n/a" if not b else f"{b['gain']:+.2f} [{b['ci95'][0]:+.2f}, {b['ci95'][1]:+.2f}]"


def cmd_report(a) -> int:
    rows = [json.loads(l) for l in CACHE.read_text(encoding="utf-8").splitlines() if l.strip()]
    res = summarise(rows)
    (OUT / "curve_aware.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    L = ["# Step 20: how much of the error is the SDR's curve (held-out set, measurement only)", "",
         "Scorer: luminance PU21-PSNR (dB, higher is better) after one exposure fitted on codes 40-110, as Steps 9-17. "
         "oracle = each frame's own exact inverse; app = the Source menu's inverse for that curve family (none for "
         "ACES 1, ACES 2, BT.2390). Gains against the 1.5 default (shoulder), 95 % interval by bootstrap over shots.", ""]
    for kind, s in res["sets"].items():
        if not s["frames"]:
            continue
        L += [f"## {kind}: {s['frames']} frames, {s['shots']} shots", "",
              "| against the shoulder | -3 EV | +3 EV |", "|---|---|---|"]
        for name, key in (("own exact inverse (oracle)", "oracle_vs_shoulder"), ("the app's menu inverse", "app_vs_shoulder"),
                          ("plain BT.1886", "bt1886_vs_shoulder")):
            L.append(f"| {name} | " + " | ".join(fmt(s[key][ev]) for ev in EVS) + " |")
        L += ["", f"Frames whose curve the app's Source menu can undo: {s['share_in_app_menu'] * 100:.0f} %.", "",
              "| curve | frames | shots | in the menu | shoulder -3 / +3 | menu -3 / +3 | oracle -3 / +3 |",
              "|---|---|---|---|---|---|---|"]
        for curve, t in s["by_curve"].items():
            mm = t["mean"]
            cell = lambda m: f"{mm[m]['pu_-3ev']:.2f} / {mm[m]['pu_+3ev']:.2f}" if m in mm else "-"
            L.append(f"| {curve} | {t['frames']} | {t['shots']} | {'yes' if t['in_app_menu'] else 'no'} | "
                     f"{cell('shoulder')} | {cell('app')} | {cell('oracle')} |")
        L.append("")
    if res["errors"]:
        L += [f"Frames not scored: {len(res['errors'])} (" + "; ".join(f"{e['asset_id']}: {e['error']}" for e in res["errors"][:5]) + ")", ""]
    (OUT / "curve_aware.md").write_text("\n".join(L), encoding="utf-8")
    print("\n".join(L))
    return 0


# ---- row 17a gate part (2) (configs/experiments/source_menu_curves_1_5.json): the menu's new entries on Meridian ----
MENU17A = {"aces1": "aces1_sdr", "aces2": "aces2_sdr", "bt2390": "bt2390_1000"}


def menu_table(name: str) -> np.ndarray:
    t = json.loads((REPO / "configs" / "source_menu_tables_1_5.json").read_text(encoding="utf-8"))["tables"][name]
    return np.asarray(t, np.float64)


def cmd_gate17a(a) -> int:
    """Each Meridian frame made with ACES 1, ACES 2 or BT.2390, scored with the engine's own table for that curve
    (the same values as native source_curve_tables_1_5.inc; BT.2390 at its one 1,000-nit entry whatever the frame's
    master) against the shoulder; per curve, 95 % interval by bootstrap over shots, seed 20261205."""
    s16.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    tables = {c: menu_table(n) for c, n in MENU17A.items()}
    rows = []
    for it in json.loads(SET.read_text(encoding="utf-8"))["items"]:
        if it["kind"] != "meridian":
            continue
        own = sc.candidate_of_recipe(json.loads(Path(s16.P(meta_path(it))).read_text(encoding="utf-8"))["sdr_render"])
        if own["curve"] not in tables:
            continue
        fr = s16.read_frame(it["sdr_path"], it["hdr_path"], "2020", WIDTH)
        if fr is None:
            continue
        codes, true = fr
        menu = np.exp2(np.interp(np.clip(codes, 0, 1) * 255.0, np.arange(256), tables[own["curve"]])).astype(np.float32)
        r = {"shot": it["shot"], "curve": own["curve"], "candidate": sc.candidate_id(own),
             "methods": {"shoulder": s16.score_pred(sc.invert(codes, s16.SHOULDER), codes, true),
                         "menu": s16.score_pred(menu, codes, true)}}
        if all(r["methods"].values()):
            rows.append(r)
    res = {"registration": "configs/experiments/source_menu_curves_1_5.json success_criteria.gate part (2)", "by_curve": {}}
    L = ["# Row 17a gate part (2): the new Source entries on Meridian (held out)", "",
         "PU21-PSNR gain of the menu entry over the shoulder on the Meridian frames made with that curve; 95 % interval by "
         "bootstrap over shots. Passes when the lower end is above 0 at -3 EV and at +3 EV.", "",
         "| entry | frames | shots | -3 EV | +3 EV | part (2) |", "|---|---|---|---|---|---|"]
    for curve, name in MENU17A.items():
        cr = [r for r in rows if r["curve"] == curve]
        b = {ev: _boot(cr, "shoulder", "menu", ev) for ev in EVS}
        ok = all(b[ev] and b[ev]["ci95"][0] > 0 for ev in EVS)
        res["by_curve"][name] = {"frames": len(cr), "shots": len({r["shot"] for r in cr}), **b, "pass": ok}
        L.append(f"| {name} | {len(cr)} | {len({r['shot'] for r in cr})} | {fmt(b['pu_-3ev'])} | {fmt(b['pu_+3ev'])} | "
                 f"{'PASS' if ok else 'FAIL'} |")
    (OUT / "menu_curves_gate.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    (OUT / "menu_curves_gate.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    return 0


# ---- 17a amendment (8 Dec 2026): BT.2390 on max(R,G,B), configs/experiments/source_menu_bt2390_maxrgb_1_5.json ----
T17B = REPO / "configs" / "source_menu_bt2390_maxrgb_table_1_5.json"
PEAK17B = 1000.0


def table17b() -> np.ndarray:
    """The entry's table, as the engine bakes it: at each video code k of a pixel's brightest channel, log2 of the
    gain that takes every channel's BT.1886 display light (k/255)^2.4 x 100 nits back through the inverse BT.2390
    EETF of a 1,000-nit master (step16_curves.inv_bt2390_eetf): log2(s / m). 0 where m is 0 (black)."""
    m = (np.arange(256, dtype=np.float64) / 255.0) ** 2.4 * 100.0
    s = sc.inv_bt2390_eetf(m[:, None], PEAK17B)[:, 0]
    return np.where(m > 1e-12, np.log2(np.maximum(s, 1e-300) / np.maximum(m, 1e-300)), 0.0)


def apply17b(codes: np.ndarray, table: np.ndarray) -> np.ndarray:
    """SDR codes (..., 3) 0..1 -> scene-linear (diffuse white 1.0): each channel's BT.1886 light, all three scaled by
    the table's gain at the brightest channel's code (linear between knots), / 203 nits."""
    c = np.clip(np.asarray(codes, np.float64), 0.0, 1.0)
    g = np.exp2(np.interp(c.max(axis=-1, keepdims=True) * 255.0, np.arange(256), table))
    return (c ** 2.4 * 100.0 * g / 203.0).astype(np.float32)


def cmd_bake17b(a) -> int:
    t = table17b()
    T17B.write_text(json.dumps({"tool": "tools/step20_curve_aware.py table17b (step16_curves.inv_bt2390_eetf)",
                                "registration": "configs/experiments/source_menu_bt2390_maxrgb_1_5.json",
                                "master_peak_nits": PEAK17B, "target_peak_nits": 100.0,
                                "index": "the brightest channel's 8-bit video code, 0..255",
                                "value": "log2 of the gain on every channel's BT.1886 light (x 100 nits), before / 203",
                                "log2_gain": [round(float(v), 9) for v in t]}, indent=1) + "\n", encoding="utf-8")
    print(f"wrote {T17B}: log2 gain at codes 128, 200, 235, 255 = "
          f"{t[128]:.4f}, {t[200]:.4f}, {t[235]:.4f}, {t[255]:.4f}")
    return 0


def cmd_gate17b(a) -> int:
    """Gate part (2) of the amendment: every Meridian frame made with BT.2390 (whatever its master's peak), the entry
    (apply17b with the baked table) against the shoulder; 95 % interval by bootstrap over shots, 20,000 draws, seed
    20261208. Passes when the lower end is above 0 at -3 EV and at +3 EV."""
    s16.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    table = np.asarray(json.loads(T17B.read_text(encoding="utf-8"))["log2_gain"], np.float64)
    rows = []
    for it in json.loads(SET.read_text(encoding="utf-8"))["items"]:
        if it["kind"] != "meridian":
            continue
        own = sc.candidate_of_recipe(json.loads(Path(s16.P(meta_path(it))).read_text(encoding="utf-8"))["sdr_render"])
        if own["curve"] != "bt2390":
            continue
        fr = s16.read_frame(it["sdr_path"], it["hdr_path"], "2020", WIDTH)
        if fr is None:
            continue
        codes, true = fr
        r = {"shot": it["shot"], "candidate": sc.candidate_id(own),
             "methods": {"shoulder": s16.score_pred(sc.invert(codes, s16.SHOULDER), codes, true),
                         "entry": s16.score_pred(apply17b(codes, table), codes, true)}}
        if all(r["methods"].values()):
            rows.append(r)
    res = {"registration": "configs/experiments/source_menu_bt2390_maxrgb_1_5.json success_criteria.gate part (2)",
           "table": str(T17B.relative_to(REPO)).replace("\\", "/"), "frames": len(rows),
           "shots": len({r["shot"] for r in rows}), "by_master": {}}
    for r in rows:
        res["by_master"][r["candidate"]] = res["by_master"].get(r["candidate"], 0) + 1
    ok = True
    for ev in EVS:
        diffs = defaultdict(list)
        for r in rows:
            m = r["methods"]
            if np.isfinite(m["shoulder"][ev]) and np.isfinite(m["entry"][ev]):
                diffs[r["shot"]].append(m["entry"][ev] - m["shoulder"][ev])
        mean, lo, hi = s10.cluster_bootstrap(diffs, draws=20000, seed=20261208)
        res[ev] = {"gain": round(mean, 3), "ci95": [round(lo, 3), round(hi, 3)]}
        ok = ok and lo > 0
    res["pass"] = ok
    L = ["# Row 17a amendment, gate part (2): BT.2390 (1,000-nit master) on max(R,G,B), Meridian (held out)", "",
         "PU21-PSNR gain of the entry over the shoulder on every Meridian frame made with BT.2390; 95 % interval by "
         "bootstrap over shots (20,000 draws, seed 20261208). Passes when the lower end is above 0 at -3 EV and at +3 EV.",
         "", f"Frames {res['frames']}, shots {res['shots']}; by the master the frame was made from: {res['by_master']}.", "",
         "| -3 EV | +3 EV | part (2) |", "|---|---|---|",
         f"| {fmt(res['pu_-3ev'])} | {fmt(res['pu_+3ev'])} | {'PASS' if ok else 'FAIL'} |"]
    (OUT / "bt2390_maxrgb_gate.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    (OUT / "bt2390_maxrgb_gate.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("score", "report", "gate17a", "bake17b", "gate17b"))
    ap.add_argument("--path-map", action="append", default=[], help="FROM=TO, e.g. 'G:\\=/mnt/g/'")
    ap.add_argument("--budget", type=float, default=0.0, help="score: seconds per run (0 = no limit)")
    a = ap.parse_args(argv)
    return {"score": cmd_score, "report": cmd_report, "gate17a": cmd_gate17a, "bake17b": cmd_bake17b,
            "gate17b": cmd_gate17b}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
