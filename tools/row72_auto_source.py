#!/usr/bin/env python3
"""RUDRA 1.5 checklist row 72 (gap 1, 9 Dec 2026): Auto Source per shot from the SDR alone, the BT.1886 shoulder (the
1.5 default) or Reinhard (the menu's own), by how the shot's highlights end. Registered before any held-out frame was
read by this rule: configs/experiments/row72_auto_source_softroll_1_5.json. Nothing here runs before Ahmed's approval
is in that file.

The rule (frozen in the registration): on up to 12 frames of the shot spread evenly, each at 960 wide in the video
codes the app reads, tools/step16_source_curve.frame_features, averaged; Reinhard when
    top230 > -2.5     (at least about 0.3 % of the picture at code 230 or above: the shot reaches near white)
    pile255 < -2      (code 255 holds under a quarter of the density of codes 245-254: no hard clip piles up)
    flat255 < 0.02    (almost no flat areas at 255)
and the BT.1886 shoulder otherwise.

    python tools/row72_auto_source.py real --set meridian|aom [--budget 160] [--path-map G:\\=/mnt/g/]
    python tools/row72_auto_source.py synthetic --shard k/n [--budget 160] [--path-map ...]
    python tools/row72_auto_source.py flicker [--video D:\\video] [--budget 160]
    python tools/row72_auto_source.py report          -> reports/row72/gate.md and gate.json

real: features of the held-out real-SDR frames (the SDR only); their scores are row 18's (reports/step20), written by
the registered scorer before this rule existed, so the rule only decides. synthetic: Step 16's test splits, never
read before, scored as Step 16 scores (960 wide, up to 3 frames a unit, luminance PU21-PSNR after one mid-tone
exposure fit). flicker: the ten check shots, Step 10's T meter, as row 24c. All resumable.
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

EXP = REPO / "configs" / "experiments" / "row72_auto_source_softroll_1_5.json"
OUT = REPO / "reports" / "row72"
STEP20 = REPO / "reports" / "step20"
ROWS = {"meridian": ["realsdr_meridian_rows_s*.jsonl"], "aom": ["realsdr_rows.jsonl", "realsdr_rows_s*.jsonl"]}
RULE = {"top230_above": -2.5, "pile255_below": -2.0, "flat255_below": 0.02}
FRAMES_PER_SHOT = 12
SEED, DRAWS = 20261209, 20000
EVS = ("pu_-3ev", "pu_+3ev")
SHOULDER, REINHARD = "bt1886_shoulder", "reinhard"
GATE = {"meridian_low_above": 0.0, "aom_low_above": -0.10, "synthetic_mean_above": -0.30,
        "synthetic_low_above": -0.60, "flicker_rise_at_most": 0.01}


# ------------------------------------------------------------------------------------------------- the rule
def decide(f: dict) -> dict:
    """The frozen rule on a shot's averaged features. Deterministic; returns the Source and its reason."""
    soft = (f["top230"] > RULE["top230_above"] and f["pile255"] < RULE["pile255_below"]
            and f["flat255"] < RULE["flat255_below"])
    if soft:
        why = "the highlights reach near white and roll off softly (few pixels at 255, no flat clipped areas)"
    elif f["top230"] <= RULE["top230_above"]:
        why = "the shot does not reach near white"
    elif f["pile255"] >= RULE["pile255_below"]:
        why = "the highlights pile up at 255 (a hard clip)"
    else:
        why = "flat clipped areas at 255"
    return {"source": REINHARD if soft else SHOULDER, "reason": why,
            "features": {k: round(float(f[k]), 6) for k in ("top230", "pile255", "flat255")}}


def mean_features(fs: list[dict]) -> dict:
    return {k: float(np.mean([f[k] for f in fs])) for k in fs[0]}


def spread(n: int, k: int = FRAMES_PER_SHOT) -> list[int]:
    """k indices spread evenly over n frames (all of them when n <= k), first and last included."""
    if n <= k:
        return list(range(n))
    return sorted({round(i * (n - 1) / (k - 1)) for i in range(k)})


def cluster_bootstrap(diffs: dict, draws: int = DRAWS, seed: int = SEED) -> tuple[float, float, float]:
    """As tools/step10_baselines.cluster_bootstrap, with this registration's seed: whole shots (or scenes) resampled,
    each draw the mean over the frames of the shots drawn."""
    shots = [np.asarray(v, np.float64) for v in diffs.values() if len(v)]
    sums = np.array([v.sum() for v in shots])
    counts = np.array([v.size for v in shots], np.float64)
    rng = np.random.default_rng(seed)
    pick = rng.integers(0, len(shots), size=(draws, len(shots)))
    means = sums[pick].sum(1) / counts[pick].sum(1)
    return float(sums.sum() / counts.sum()), float(np.percentile(means, 2.5)), float(np.percentile(means, 97.5))


# ------------------------------------------------------------------------------------------------- runs
def approved() -> bool:
    return EXP.exists() and "approved" in json.loads(EXP.read_text(encoding="utf-8"))


def _done(path: Path, key: str) -> set:
    if not path.exists():
        return set()
    return {json.loads(l)[key] for l in path.read_text(encoding="utf-8").splitlines() if l.strip()}


def cmd_real(a) -> int:
    import cv2
    import step16_source_curve as s16
    import step20_realsdr as rs
    s16.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    items = json.loads(rs.SETS[a.set].read_text(encoding="utf-8"))["items"]
    OUT.mkdir(parents=True, exist_ok=True)
    out = OUT / f"features_{a.set}.jsonl"
    # only the frames the rule reads: up to 12 per shot, spread by frame index
    by = defaultdict(list)
    for it in items:
        by[f"{it['title']}:{it['shot']}"].append(it)
    want = []
    for shot, its in sorted(by.items()):
        its = sorted(its, key=lambda i: i["frame_index"])
        want += [(shot, its[i]) for i in spread(len(its))]
    done = _done(out, "asset_id")
    t0, n = time.time(), 0
    with out.open("a", encoding="utf-8") as f:
        for shot, it in want:
            if it["asset_id"] in done:
                continue
            if a.budget and time.time() - t0 > a.budget:
                print(f"{a.set}: {len(done) + n} of {len(want)} frames: run again", flush=True)
                return 3
            p = rs.P(it["sdr_path"])
            sdr = cv2.imread(p, cv2.IMREAD_UNCHANGED)
            if sdr is None:
                sdr = cv2.imread(p, cv2.IMREAD_UNCHANGED)          # a network drive drops a read now and then
            row = {"asset_id": it["asset_id"], "shot": shot}
            if sdr is None:
                row["error"] = "unreadable"
            else:
                h, w = sdr.shape[:2]
                scale = 65535.0 if sdr.dtype == np.uint16 else 255.0
                png = cv2.resize(sdr[..., ::-1].astype(np.float32) / scale, (rs.WIDTH, max(1, round(h * rs.WIDTH / w))),
                                 interpolation=cv2.INTER_AREA)
                codes = png if it.get("sdr_kind") == "codes8" else rs.video_codes(png)   # as step20_realsdr.read
                row["features"] = s16.frame_features(codes)
            f.write(json.dumps(row) + "\n")
            f.flush()
            n += 1
    print(f"{a.set}: all {len(want)} frames read", flush=True)
    return 0


def cmd_synthetic(a) -> int:
    import step16_source_curve as s16
    import step20_realsdr as rs
    s16.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    k, n = (int(v) for v in a.shard.split("/"))
    OUT.mkdir(parents=True, exist_ok=True)
    out = OUT / f"synthetic_s{k}of{n}.jsonl"
    done = _done(out, "unit")
    todo = [u for u in s16._units("test", (k, n)) if u["unit"] not in done]
    t0, m = time.time(), 0
    with out.open("a", encoding="utf-8") as f:
        for u in todo:
            if a.budget and time.time() - t0 > a.budget:
                print(f"synthetic {k}/{n}: {len(todo) - m} units left: run again", flush=True)
                return 3
            rec, mixed = s16.recipe_of(u)
            row = {"unit": u["unit"], "scene": u["scene"], "source": u["source"], "path": rec.get("path") if rec else None,
                   "mixed": mixed}
            frs = [s16.read_frame(s, h, u["primaries"], s16.TEST_WIDTH) for s, h in u["frames"]]
            frs = [x for x in frs if x is not None]
            if not frs:
                row["skipped"] = "unreadable"
            else:
                d = decide(s16.unit_features([c for c, _ in frs]))
                again = decide(s16.unit_features([c.copy() for c, _ in frs]))
                per = defaultdict(list)
                for codes, true in frs:
                    for name in (SHOULDER, REINHARD):
                        r = s16.score_pred(rs.predict(codes, rs.MENU[name]), codes, true)
                        if r is not None:
                            per[name].append(r)
                if len(per[SHOULDER]) == 0 or len(per[REINHARD]) == 0:
                    row["skipped"] = "no mid-tones to fit the exposure"
                    row["decision"] = d
                else:
                    row.update(decision=d, same=again == d, frames=len(frs),
                               scores={nm: {ev: float(np.mean([x[ev] for x in v])) for ev in EVS} for nm, v in per.items()})
            f.write(json.dumps(row) + "\n")
            f.flush()
            m += 1
    print(f"synthetic {k}/{n}: all units scored", flush=True)
    return 0


def cmd_flicker(a) -> int:
    import step10_baselines as s10
    import step10_flicker as fl
    import step16_source_curve as s16
    import step20_realsdr as rs
    OUT.mkdir(parents=True, exist_ok=True)
    to2020 = lambda v: (v.astype(np.float64) @ np.asarray(s10.M709_2020, np.float64).T * 203.0).astype(np.float32)
    t0 = time.time()
    for mv in sorted(p for p in Path(a.video).iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mxf")):
        res = OUT / f"flicker_{mv.stem}.json"
        if res.exists():
            continue
        if a.budget and time.time() - t0 > a.budget:
            print("flicker: run again for the shots left", flush=True)
            return 3
        feats = [s16.frame_features(fr.astype(np.float32) / 255.0) for fr in fl.frames(mv, 960)]
        idx = spread(len(feats))
        d = decide(mean_features([feats[i] for i in idx]))
        again = decide(mean_features([dict(feats[i]) for i in idx]))
        row = {"shot": mv.name, "frames": len(feats), "decision": d, "same": again == d}
        if d["source"] == REINHARD:
            ms, mr = fl.Meter(), fl.Meter()
            for fr in fl.frames(mv, 960):
                c = fr.astype(np.float32) / 255.0
                ms.add(fr, to2020(rs.predict(c, rs.MENU[SHOULDER])))
                mr.add(fr, to2020(rs.predict(c, rs.MENU[REINHARD])))
            row.update(t_shoulder=ms.p95()[0], t_reinhard=mr.p95()[0])
        res.write_text(json.dumps(row), encoding="utf-8")
        print(row, flush=True)
    return 0


# ------------------------------------------------------------------------------------------------- report
def _read(pattern_list, folder: Path) -> list[dict]:
    rows = {}
    for pat in pattern_list:
        for p in sorted(folder.glob(pat)):
            for l in p.read_text(encoding="utf-8").splitlines():
                if l.strip():
                    r = json.loads(l)
                    rows[r.get("asset_id") or r.get("unit")] = r
    return list(rows.values())


def real_result(name: str) -> dict | None:
    feats = _read([f"features_{name}.jsonl"], OUT)
    if not feats:
        return None
    by = defaultdict(list)
    for r in feats:
        if "features" in r:
            by[r["shot"]].append(r["features"])
    decisions = {s: decide(mean_features(v)) for s, v in by.items()}
    scored = [r for r in _read(ROWS[name], STEP20) if SHOULDER in r.get("methods", {}) and REINHARD in r.get("methods", {})]
    out = {"shots": len({r["shot"] for r in scored}), "frames": len(scored),
           "shots_decided": len(decisions), "reinhard_shots": sum(d["source"] == REINHARD for d in decisions.values())}
    missing = {r["shot"] for r in scored} - set(decisions)
    if missing:
        out["missing_decisions"] = sorted(missing)
        return out
    for ev in EVS:
        rule, always = defaultdict(list), defaultdict(list)
        for r in scored:
            g = r["methods"][REINHARD][ev] - r["methods"][SHOULDER][ev]
            rule[r["shot"]].append(g if decisions[r["shot"]]["source"] == REINHARD else 0.0)
            always[r["shot"]].append(g)
        out[ev] = {"rule": cluster_bootstrap(rule), "reinhard_always": cluster_bootstrap(always)}
    out["decisions"] = decisions
    return out


def synthetic_result() -> dict | None:
    rows = _read(["synthetic_s*.jsonl"], OUT)
    if not rows:
        return None
    sc = [r for r in rows if "scores" in r]
    out = {"units": len(rows), "scored": len(sc), "skipped": len(rows) - len(sc),
           "reinhard_units": sum(r["decision"]["source"] == REINHARD for r in sc),
           "same_output": all(r.get("same", True) for r in sc)}
    for ev in EVS:
        d = defaultdict(list)
        for r in sc:
            g = r["scores"][REINHARD][ev] - r["scores"][SHOULDER][ev]
            d[r["scene"]].append(g if r["decision"]["source"] == REINHARD else 0.0)
        out[ev] = cluster_bootstrap(d)
    per = defaultdict(lambda: [0, 0, 0.0, 0.0])
    for r in sc:
        p = per[f"{r['source']}:{r.get('path')}"]
        p[0] += 1
        if r["decision"]["source"] == REINHARD:
            p[1] += 1
            p[2] += r["scores"][REINHARD]["pu_-3ev"] - r["scores"][SHOULDER]["pu_-3ev"]
            p[3] += r["scores"][REINHARD]["pu_+3ev"] - r["scores"][SHOULDER]["pu_+3ev"]
    out["per_path"] = {k: {"units": v[0], "reinhard": v[1], "gain_-3ev": v[2] / v[0], "gain_+3ev": v[3] / v[0]}
                       for k, v in sorted(per.items())}
    return out


def rise(r: dict) -> float:
    """T's rise in stops at the meter's own resolution: step10_flicker.Meter reports bin edges 0.001 stop apart, and a
    float subtraction of two edges reads 0.010000000000000009 for a rise of exactly ten bins."""
    return round((r["t_reinhard"] or 0) - (r["t_shoulder"] or 0), 6)


def cmd_report(a) -> int:
    rep = {"rule": RULE, "gate": GATE}
    rep["meridian"], rep["aom"], rep["synthetic"] = real_result("meridian"), real_result("aom"), synthetic_result()
    flk = [json.loads(p.read_text(encoding="utf-8")) for p in sorted(OUT.glob("flicker_*.json"))]
    rep["flicker"] = flk
    v = {}
    m, o, s = rep["meridian"], rep["aom"], rep["synthetic"]
    if m and "pu_-3ev" in m:
        v["(1) Meridian encode: both lower ends above 0"] = all(m[ev]["rule"][1] > GATE["meridian_low_above"] for ev in EVS)
    if o and "pu_-3ev" in o:
        v["(2) aom pairs: both lower ends above -0.10"] = all(o[ev]["rule"][1] > GATE["aom_low_above"] for ev in EVS)
    if s and s["scored"]:
        v["(3) synthetic: means above -0.30 and lower ends above -0.60"] = all(
            s[ev][0] > GATE["synthetic_mean_above"] and s[ev][1] > GATE["synthetic_low_above"] for ev in EVS)
    if len(flk) == 10:
        v["(4) flicker: no shot sent to Reinhard up more than 0.01 stop"] = all(
            r["decision"]["source"] != REINHARD or rise(r) <= GATE["flicker_rise_at_most"]
            for r in flk)
    same = [r.get("same", True) for r in flk] + ([s["same_output"]] if s else [])
    v["(5) same input, same output"] = all(same)
    complete = len(v) == 5
    rep["verdict"] = ("PASS" if all(v.values()) else "FAIL") if complete else (
        "FAIL" if not all(v.values()) else "incomplete: run the parts left")
    rep["gates"] = v
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "gate.json").write_text(json.dumps(rep, indent=1), encoding="utf-8")
    L = ["# Row 72: Auto Source per shot, the BT.1886 shoulder or Reinhard by how the highlights end", "",
         "Registration: configs/experiments/row72_auto_source_softroll_1_5.json. Gains against the shoulder (the 1.5 "
         "default), luminance PU21-PSNR dB, 95 % interval by bootstrap over shots (synthetic: over scenes).", ""]
    for nm, title in (("meridian", "Meridian encode (143 shots)"), ("aom", "aom pairs (Meridian + Sol Levante, 12 shots)")):
        r = rep[nm]
        if not r or "pu_-3ev" not in r:
            L += [f"## {title}: not complete", ""]
            continue
        L += [f"## {title}", "", f"{r['frames']} frames; the rule sends {r['reinhard_shots']} of {r['shots_decided']} shots to Reinhard.", "",
              "| | -3 EV | +3 EV |", "| --- | --- | --- |"]
        for k, lab in (("rule", "the rule"), ("reinhard_always", "Reinhard on every shot (reported)")):
            L.append(f"| {lab} | " + " | ".join(f"{r[ev][k][0]:+.2f} [{r[ev][k][1]:+.2f}, {r[ev][k][2]:+.2f}]" for ev in EVS) + " |")
        L.append("")
    if s and s["scored"]:
        L += ["## Synthetic open-curve renders (Step 16's test splits)", "",
              f"{s['scored']} units scored ({s['skipped']} skipped); the rule sends {s['reinhard_units']} to Reinhard. "
              f"-3 EV {s['pu_-3ev'][0]:+.2f} [{s['pu_-3ev'][1]:+.2f}, {s['pu_-3ev'][2]:+.2f}], "
              f"+3 EV {s['pu_+3ev'][0]:+.2f} [{s['pu_+3ev'][1]:+.2f}, {s['pu_+3ev'][2]:+.2f}].", "",
              "| source:path | units | sent to Reinhard | mean gain -3 / +3 EV |", "| --- | ---: | ---: | --- |"]
        for k2, p in s["per_path"].items():
            L.append(f"| {k2} | {p['units']} | {p['reinhard']} | {p['gain_-3ev']:+.2f} / {p['gain_+3ev']:+.2f} |")
        L.append("")
    if flk:
        L += ["## Check shots", "", "| shot | Source | why | T shoulder | T Reinhard |", "| --- | --- | --- | ---: | ---: |"]
        for r in flk:
            d = r["decision"]
            L.append(f"| {r['shot']} | {d['source']} | {d['reason']} | {r.get('t_shoulder', '-')} | {r.get('t_reinhard', '-')} |")
        L.append("")
    L += ["## Gate", ""] + [f"- {k}: {'PASS' if ok else 'FAIL'}" for k, ok in v.items()] + ["", f"**{rep['verdict']}**"]
    (OUT / "gate.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("real", "synthetic", "flicker", "report"))
    ap.add_argument("--set", choices=("meridian", "aom"))
    ap.add_argument("--shard", default="0/1")
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--budget", type=float, default=0, help="seconds; 0 = until done")
    ap.add_argument("--path-map", action="append", default=[], help="FROM=TO for the corpora's paths")
    a = ap.parse_args(argv)
    if a.cmd != "report" and not approved():
        print(f"{EXP.name} has no approval yet: no held-out frame is read before it")
        return 1
    if a.cmd == "real" and not a.set:
        ap.error("real needs --set meridian or --set aom")
    return {"real": cmd_real, "synthetic": cmd_synthetic, "flicker": cmd_flicker, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
