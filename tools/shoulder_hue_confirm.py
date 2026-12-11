#!/usr/bin/env python3
"""1.5 picture quality: configs/experiments/shoulder_hue_kept_1_5.json, Step 14's frozen rule (a = 0.5, b = 0) against
today's per-channel BT.1886 shoulder on Netflix Chimera and Sparks (never used by Step 14).

    python tools/shoulder_hue_confirm.py collect [--budget MIN] [--path-map "G:\\=/path/to/g/"]
    python tools/shoulder_hue_confirm.py report
    python tools/shoulder_hue_confirm.py skin [--path-map ...]      # amendment_2026_12_03_skin: the SetA holdout
    python tools/shoulder_hue_confirm.py skin-report

collect, per clip of netflix_clips/video_manifest.jsonl: the middle frame (5th of 9) scored as Step 14 scores
(step14_highlight_colour.measure with the shoulder's exposure fit), and the clip's flicker T p95 over its 9 frames
(step10_flicker.Meter) for the rule and the shoulder; below the knee bit for bit, P3 and determinism on the scored
frame. Resumable (reports/shoulder_hue/rows.jsonl). report: the gate, bootstrap over scene_id, seed 20261203.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
import time
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))
import step9_baselines as b9  # noqa: E402
import step14_highlight_colour as s14  # noqa: E402
import step16_source_curve as sd  # noqa: E402

MANIFEST = "G:\\datasets\\corpora\\rudra_1_5_mix2\\netflix_clips\\video_manifest.jsonl"
from rudra.fxtd_names import real_path as _real_path  # noqa: E402  FXTD datasets: the folder's real name on this machine
SetA = _real_path("G:\\datasets\\corpora\\rudra_seta_holdout_20261203\\sdr_hdr_manifest.jsonl")   # HOLDOUT ONLY
OUT = REPO / "reports" / "shoulder_hue"
A, B = 0.5, 0.0                    # Step 14's frozen rule, unchanged
MIN_HL_PX = 200
SEED, DRAWS = 20261203, 20000
LIMITS = {"de_hl_colour": ("upper", 0.0), "pu_-3ev": ("lower", -0.10), "pu_+3ev": ("lower", -0.10),
          "de_skin": ("upper", 0.5), "t_p95": ("upper", 0.01)}


def clips():
    return [json.loads(l) for l in Path(sd.P(MANIFEST)).read_text(encoding="utf-8").splitlines() if l.strip()]


def codes_of(path: str) -> np.ndarray | None:
    im = cv2.imread(sd.P(path), cv2.IMREAD_COLOR)
    if im is None:
        return None
    h, w = im.shape[:2]
    size = (s14.WIDTH, max(1, round(h * s14.WIDTH / w)))
    return cv2.resize(im[..., ::-1].astype(np.float32) / 255.0, size, interpolation=cv2.INTER_AREA)


def flicker(sdr_paths) -> dict:
    import step10_flicker as fl
    meters = {"rule": fl.Meter(), "shoulder": fl.Meter()}
    for p in sdr_paths:
        c = codes_of(p)
        if c is None:
            return {"error": f"unreadable {p}"}
        c8 = np.rint(c * 255.0).astype(np.uint8)   # the meter reads 8-bit codes, as step10_flicker decodes them
        meters["rule"].add(c8, s14.render(c, A, B))
        meters["shoulder"].add(c8, s14.render(c, 0.0, 0.0))
    out = {}
    for k, m in meters.items():
        p95, n = m.p95()
        out[k] = {"t_p95": p95, "pixels": n}
    return out


def cmd_collect(a) -> int:
    rows = OUT / "rows.jsonl"
    OUT.mkdir(parents=True, exist_ok=True)
    done = {json.loads(l)["clip"] for l in rows.read_text(encoding="utf-8").splitlines() if l.strip()} if rows.exists() else set()
    cl = clips()
    print(f"{len(cl)} clips, {len(done)} done", flush=True)
    t0 = time.time()
    with rows.open("a", encoding="utf-8") as f:
        for c in cl:
            if c["clip_id"] in done:
                continue
            if a.budget and (time.time() - t0) / 60.0 > a.budget:
                print("budget reached: run again to go on")
                return 0
            sdr, hdr = c["sdr_frames"], c["hdr_frames"]
            mid = len(sdr) // 2
            row = {"clip": c["clip_id"], "scene": c["scene_id"], "title": c["title"], "split": c.get("split")}
            fr = sd.read_frame(sdr[mid], hdr[mid], "2020", s14.WIDTH)
            if fr is None:
                row["skipped"] = "unreadable"
            else:
                codes, true = fr
                n_hl = int((codes.max(-1) > s14.KNEE).sum())
                row["n_hl"] = n_hl
                k = s14.shoulder_k(codes, true)
                if k is None:
                    row["skipped"] = "no mid-tones"
                else:
                    r1, r2, sh = s14.render(codes, A, B), s14.render(codes, A, B), s14.render(codes, 0.0, 0.0)
                    bk = s14.below_knee(codes)
                    row.update({"rule": s14.measure(codes, true, A, B, k), "shoulder": s14.measure(codes, true, 0.0, 0.0, k),
                                "below_knee_equal": bool(np.array_equal(r1[bk], sh[bk])),
                                "same_output": hashlib.sha256(r1.tobytes()).digest() == hashlib.sha256(r2.tobytes()).digest()})
                row["flicker"] = flicker(sdr)
            f.write(json.dumps(row) + "\n")
            f.flush()
            done.add(c["clip_id"])
            if len(done) % 20 == 0:
                print(f"{len(done)}/{len(cl)}", flush=True)
    print("collect: all clips done")
    return 0


def bootstrap(diffs: dict) -> tuple[float, float, float]:
    shots = [np.asarray(v, np.float64) for v in diffs.values() if len(v)]
    sums = np.array([v.sum() for v in shots])
    counts = np.array([v.size for v in shots], np.float64)
    mean = float(sums.sum() / counts.sum())
    rng = np.random.default_rng(SEED)
    pick = rng.integers(0, len(shots), size=(DRAWS, len(shots)))
    means = sums[pick].sum(1) / counts[pick].sum(1)
    return mean, float(np.percentile(means, 2.5)), float(np.percentile(means, 97.5))


def cmd_report(a) -> int:
    rows = [json.loads(l) for l in (OUT / "rows.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
    scored = [r for r in rows if "rule" in r]
    res, md = {"rule": {"a": A, "b": B}, "clips": len(rows), "scored": len(scored), "parts": {}}, []
    md += ["# BT.1886 shoulder, hue kept (Step 14's a = 0.5): Netflix Chimera + Sparks", "",
           f"{len(rows)} clips, {len(scored)} scored frames. Rule minus shoulder, mean with a 95 % interval by bootstrap "
           f"over scenes (seed {SEED}).", ""]
    all_ok = True
    for title in (None, "chimera", "sparks"):
        sub = [r for r in scored if title is None or r["title"] == title]
        label = "all" if title is None else title
        for key in ("de_hl_colour", "de_hl", "de_hl230", "pu_-3ev", "pu_+3ev", "de_skin", "t_p95"):
            diffs = {}
            for r in sub:
                if key == "t_p95":
                    fl = r.get("flicker", {})
                    v1, v0 = fl.get("rule", {}).get("t_p95"), fl.get("shoulder", {}).get("t_p95")
                else:
                    if key.startswith("de_hl") and r.get("n_hl", 0) < MIN_HL_PX:
                        continue
                    v1, v0 = r["rule"].get(key), r["shoulder"].get(key)
                if v1 is None or v0 is None:
                    continue
                diffs.setdefault(r["scene"], []).append(v1 - v0)
            if not diffs:
                continue
            mean, lo, hi = bootstrap(diffs)
            e = {"mean": round(mean, 4), "ci95": [round(lo, 4), round(hi, 4)], "n": sum(len(v) for v in diffs.values()),
                 "scenes": len(diffs)}
            gated = title is None and key in LIMITS
            if gated:
                side, lim = LIMITS[key]
                e["pass"] = bool(hi < lim) if side == "upper" else bool(lo > lim)
                all_ok = all_ok and e["pass"]
            res["parts"][f"{label}/{key}"] = e
            md.append(f"- {label}, {key}: {mean:+.4f} [{lo:+.4f}, {hi:+.4f}] ({e['n']} over {e['scenes']} scenes)"
                      + (f": {'PASS' if e['pass'] else 'FAIL'}" if gated else ""))
        md.append("")
    p3 = sum(r["rule"]["outside_p3"] for r in scored)
    bk = all(r["below_knee_equal"] for r in scored)
    same = all(r["same_output"] for r in scored)
    part5 = p3 == 0 and bk and same
    res["parts"]["part5"] = {"outside_p3": p3, "below_knee_equal": bk, "same_output": same, "pass": part5}
    md.append(f"- part 5: pixels outside P3 {p3}, below the knee equal {bk}, same output {same}: {'PASS' if part5 else 'FAIL'}")
    verdict = "PASS" if all_ok and part5 else "FAIL"
    res["verdict"] = verdict
    md += ["", f"Gate: **{verdict}**"]
    (OUT / "report.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    (OUT / "report.md").write_text("\n".join(md) + "\n", encoding="utf-8")
    print("\n".join(md))
    return 0


def cmd_skin(a) -> int:
    """amendment_2026_12_03_skin: per SetA shot (a unit, as Step 14's units: up to 3 frames spread over the shot, the
    middle one scored), Step 14's measure for the rule and the shoulder."""
    rows_path = OUT / "seta.jsonl"
    OUT.mkdir(parents=True, exist_ok=True)
    done = {json.loads(l)["unit"] for l in rows_path.read_text(encoding="utf-8").splitlines() if l.strip()} if rows_path.exists() else set()
    man = [json.loads(l) for l in Path(sd.P(SetA)).read_text(encoding="utf-8").splitlines() if l.strip()]
    units: dict = {}
    for r in man:
        units.setdefault(f"{r['scene_id']}|{r.get('shot')}", {"scene": r["scene_id"], "frames": []})["frames"].append(
            (r["sdr_path"], r["hdr_path"]))
    t0 = time.time()
    with rows_path.open("a", encoding="utf-8") as f:
        for key, u in sorted(units.items()):
            if key in done:
                continue
            if a.budget and (time.time() - t0) / 60.0 > a.budget:
                print("budget reached: run again to go on")
                return 0
            fr = sorted(u["frames"], key=lambda t: t[0])
            k = min(3, len(fr))
            picks = [fr[round(i * (len(fr) - 1) / max(k - 1, 1))] for i in range(k)]
            s_, h_ = picks[k // 2]
            row = {"unit": key, "scene": u["scene"]}
            got = sd.read_frame(s_, h_, "2020", s14.WIDTH)
            kk = None if got is None else s14.shoulder_k(*got)
            if got is None or kk is None:
                row["skipped"] = "unreadable" if got is None else "no mid-tones"
            else:
                codes, true = got
                row.update({"rule": s14.measure(codes, true, A, B, kk), "shoulder": s14.measure(codes, true, 0.0, 0.0, kk)})
            f.write(json.dumps(row) + "\n")
            f.flush()
    print(f"skin: {len(units)} units done")
    return 0


def cmd_skin_report(a) -> int:
    rows = [json.loads(l) for l in (OUT / "seta.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
    scored = [r for r in rows if "rule" in r]
    md = ["# Skin on the SetA holdout (amendment_2026_12_03_skin)", "",
          f"{len(rows)} shots, {len(scored)} scored. Rule minus shoulder, bootstrap over shots (seed {SEED}).", ""]
    res = {"units": len(rows), "scored": len(scored), "parts": {}}
    for key in ("de_skin", "de_hl_colour", "de_hl", "de_hl230", "pu_-3ev", "pu_+3ev"):
        diffs = {}
        for r in scored:
            if key == "de_skin" and r["rule"].get("n_skin", 0) < MIN_HL_PX:
                continue                       # >= 200 skin highlight pixels, from the codes
            if key.startswith("de_hl") and r["rule"].get("n_hl", 0) < MIN_HL_PX:
                continue
            v1, v0 = r["rule"].get(key), r["shoulder"].get(key)
            if v1 is None or v0 is None:
                continue
            diffs.setdefault(r["scene"], []).append(v1 - v0)
        if not diffs:
            continue
        mean, lo, hi = bootstrap(diffs)
        e = {"mean": round(mean, 4), "ci95": [round(lo, 4), round(hi, 4)], "n": sum(len(v) for v in diffs.values())}
        if key == "de_skin":
            e["pass"] = bool(hi < 0.5)
        res["parts"][key] = e
        md.append(f"- {key}: {mean:+.4f} [{lo:+.4f}, {hi:+.4f}] ({e['n']} shots)"
                  + (f": {'PASS' if e['pass'] else 'FAIL'} (upper end < +0.5)" if key == "de_skin" else " (reported)"))
    verdict = "PASS" if res["parts"].get("de_skin", {}).get("pass") else "FAIL"
    res["verdict"] = verdict
    md += ["", f"Skin decision: **{verdict}**"]
    (OUT / "seta_report.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    (OUT / "seta_report.md").write_text("\n".join(md) + "\n", encoding="utf-8")
    print("\n".join(md))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["collect", "report", "skin", "skin-report"])
    ap.add_argument("--budget", type=float, default=0.0)
    ap.add_argument("--path-map", action="append", default=[], help='"G:\\=/mnt/g/": corpus paths on this machine')
    a = ap.parse_args(argv)
    sd.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    return {"collect": cmd_collect, "report": cmd_report, "skin": cmd_skin, "skin-report": cmd_skin_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
