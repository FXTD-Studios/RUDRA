#!/usr/bin/env python3
"""1.5: gate parts (2)-(4) of configs/experiments/clipfill_composite_gain_1_5.json (amendment_2026_12_03_shoulder).

The native analytic master (rudra-native master analytic) before and after the clip fill's handover change, from the
same build: "before" passes "clip_fill_legacy_residual": true (the fill handed to composite() as a residual against
its own baseline, as 3221906 did), "after" the gain itself.

    python tools/clipfill_gate.py truth   [--budget MIN]   # (2) Meridian PU21 inside the clipped region, vs the HDR truth
    python tools/clipfill_gate.py colour                   # (4) C_master on 04, 01V, 03V
    python tools/clipfill_gate.py flicker [--budget MIN]   # (3) T p95 on the ten check shots (every movie in --video)
    python tools/clipfill_gate.py report                   # reports/clipfill_gate/report.md and .json, the verdict

  truth    the Step 10 frozen frames (configs/compare_set_step10.json) whose clipped region (source max code >= 250
           at 960 wide) has at least 200 pixels, chosen from the codes alone (genfill_gate4.selection); the SDR as
           tools/step10_baselines.py inputs wrote it (bench/step10/input709); scored as genfill_gate4 scores: one
           exposure fitted on the mid-tones, luminance PU21-PSNR at -3 (gated), 0 and +3 EV inside the region.
           Gated: Meridian, the 1.5 default (BT.1886 shoulder), after minus before at -3 EV, mean with a 95 %
           interval by bootstrap over shots (seed 20261201); pass when the lower end is above -0.10 dB. BT.1886 and
           the camera moves are reported.
  colour   the stills of tmp/V5_FRESH_FILLS_1_5.ps1 (G:/rudra_training/v5_fresh_1_5/<shot>/frames), 9 frames a
           shot, lossy source on (8-bit H.264, as the app reads them), BT.1886 shoulder: tools/colour_gate.py on the
           masters; pass when after's bright saturation change and hue median are within 2 points / 0.5 degree of
           before's (or better).
  flicker  every movie in --video decoded at 960 wide (step10_flicker.frames), each frame's master, lossy source
           on, BT.1886 shoulder, measured with step10_flicker.Meter; pass when no shot's T p95 is more than 0.01 EV
           above before's.

CPU only. Resumable: each part keeps rows in reports/clipfill_gate/<part>.jsonl and skips what is done. Masters are
rendered in a work folder and removed once scored (--keep keeps them).
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))
import step10_baselines as s10  # noqa: E402
import step9_baselines as b9  # noqa: E402
import genfill_gate4 as g4  # noqa: E402

OUT = REPO / "reports" / "clipfill_gate"
WORK = REPO / "bench" / "clipfill_gate"
INPUTS = REPO / "bench" / "step10" / "input709"
FRESH = Path("G:/rudra_training/v5_fresh_1_5")
COLOUR_SHOTS = ("v02_04", "01V", "03V")
GATED_CURVE = "bt1886_shoulder"
CURVES = ("bt1886_shoulder", "bt1886")
VARIANTS = {"before": True, "after": False}        # clip_fill_legacy_residual
PU_LIMIT, FLICKER_LIMIT, SAT_POINTS, HUE_DEG = -0.10, 0.01, 0.02, 0.5


def cli_path(arg: str) -> str:
    """rudra-native, with the PATH its DLLs need (as tools/bisect_09v_specks.py gives it)."""
    build = Path(arg).resolve().parents[2]
    extra = [build / "tests" / "Release"]
    cache = build / "CMakeCache.txt"
    if cache.is_file():
        m = re.search(r"^OpenCV_DIR:\w+=(.*)$", cache.read_text(encoding="utf-8", errors="replace"), re.M)
        if m:
            extra.append(Path(m.group(1).strip()).parent / "bin")
    os.environ["PATH"] = os.pathsep.join(str(p) for p in extra if p.is_dir()) + os.pathsep + os.environ.get("PATH", "")
    return arg


def render(cli: str, png: Path, exr: Path, curve: str, legacy: bool, lossy: bool) -> None:
    params = {"source_curve": curve, "container": "acescg", "clip_fill_legacy_residual": legacy, "lossy_source": lossy}
    r = subprocess.run([cli, "master", "analytic", str(png), "--out", str(exr), "--params", json.dumps(params)],
                       capture_output=True, text=True)
    if r.returncode != 0 or not exr.is_file():
        why = (r.stderr or r.stdout).strip()[-300:]
        if r.returncode in (3221225781, -1073741515):
            why = "a DLL it needs is not on the PATH"
        sys.exit(f"rudra-native failed on {png.name} ({r.returncode}): {why}")


def read_ap1(exr: Path, size=None) -> np.ndarray:
    from rudra.delivery.exr import read_exr
    rgb = np.asarray(read_exr(exr)[0], np.float32)[..., :3]
    if size is not None and (rgb.shape[1], rgb.shape[0]) != tuple(size):
        rgb = cv2.resize(rgb, size, interpolation=cv2.INTER_AREA)
    return rgb


def nits(ap1: np.ndarray) -> np.ndarray:
    return np.maximum(ap1 @ s10.AP1_2020.T, 0.0) * 203.0


def done_keys(path: Path) -> set:
    if not path.is_file():
        return set()
    return {json.loads(l)["key"] for l in path.read_text(encoding="utf-8").splitlines() if l.strip()}


def append(path: Path, row: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a", encoding="utf-8") as f:
        f.write(json.dumps(row) + "\n")


def cmd_truth(a) -> int:
    rows = OUT / "truth.jsonl"
    done = done_keys(rows)
    sel_file = OUT / "truth_selection.json"
    if sel_file.is_file():
        sel = json.loads(sel_file.read_text(encoding="utf-8"))
    else:   # from the codes alone, before any master (as genfill_gate4 chooses)
        sel = g4.selection(s10.items())
        OUT.mkdir(parents=True, exist_ok=True)
        sel_file.write_text(json.dumps(sel, indent=1), encoding="utf-8")
    print(f"{len(sel)} frames with a clipped region of 200 px or more; {len(done)} scored", flush=True)
    t0 = time.time()
    for it in sel:
        key = s10.file_id(it)
        if key in done:
            continue
        if a.budget and (time.time() - t0) / 60.0 > a.budget:
            print("budget reached: run again to go on")
            return 0
        png = INPUTS / f"{key}.png"
        if not png.is_file():
            sys.exit(f"no {png}: run python tools/step10_baselines.py inputs --out bench/step10/input709 first")
        r = s10.read(it)
        if r is None:
            append(rows, {"key": key, "error": "unreadable"})
            continue
        codes, true = r
        size = (codes.shape[1], codes.shape[0])
        region = np.rint(codes * 255.0).max(-1) >= g4.REGION_CODE
        ty = true @ b9.W2020
        work = WORK / "truth" / key
        work.mkdir(parents=True, exist_ok=True)
        row = {"key": key, "kind": it["kind"], "shot": it["shot"], "region_px": int(region.sum()), "scores": {}}
        for curve in CURVES:
            for name, legacy in VARIANTS.items():
                exr = work / f"{curve}_{name}.exr"
                if not exr.is_file():
                    render(a.cli, png, exr, curve, legacy, False)
                p = nits(read_ap1(exr, size))
                k = s10.fit(p @ b9.W2020, ty, codes.max(-1))
                if k is None:
                    row["scores"][f"{curve}/{name}"] = {"skipped": "too few mid-tone pixels"}
                    continue
                row["scores"][f"{curve}/{name}"] = g4.region_scores((p * k) @ b9.W2020, ty, region)
        append(rows, row)
        if not a.keep:
            shutil.rmtree(work, ignore_errors=True)
        s = row["scores"].get(f"{GATED_CURVE}/after", {}), row["scores"].get(f"{GATED_CURVE}/before", {})
        if "pu_-3ev" in s[0] and "pu_-3ev" in s[1]:
            print(f"{key}: shoulder PU21 -3 EV after - before {s[0]['pu_-3ev'] - s[1]['pu_-3ev']:+.3f} dB", flush=True)
    print("truth: all frames scored")
    return 0


def cmd_colour(a) -> int:
    import colour_gate as cg
    rows = OUT / "colour.jsonl"
    done = done_keys(rows)
    for shot in COLOUR_SHOTS:
        frames = sorted((FRESH / shot / "frames").glob("*.png"))
        if not frames:
            sys.exit(f"no stills in {FRESH / shot / 'frames'}")
        picks = sorted({int(k) for k in np.linspace(0, len(frames) - 1, 9)})
        for name, legacy in VARIANTS.items():
            key = f"{shot}/{name}"
            if key in done:
                continue
            work = WORK / "colour" / shot / name
            work.mkdir(parents=True, exist_ok=True)
            measured = []
            for k in picks:
                exr = work / f"{frames[k].stem}.exr"
                if not exr.is_file():
                    render(a.cli, frames[k], exr, GATED_CURVE, legacy, True)
                im = cv2.imread(str(frames[k]), cv2.IMREAD_UNCHANGED)[..., :3][..., ::-1]
                codes = im.astype(np.float32) / (65535.0 if im.dtype == np.uint16 else 255.0)
                measured.append(cg.measure(codes, read_ap1(exr), "ap1", "bt1886"))
            r = cg.summarise(measured)
            append(rows, {"key": key, "shot": shot, "variant": name, "summary": r})
            if not a.keep:
                shutil.rmtree(work, ignore_errors=True)
            b = r["ranges"]["bright"]
            print(f"{key}: bright saturation {b.get('saturation_change')}, hue median {b.get('hue_median_deg')}", flush=True)
    print("colour: done")
    return 0


def cmd_flicker(a) -> int:
    import step10_flicker as fl
    rows = OUT / "flicker.jsonl"
    done = done_keys(rows)
    movies = sorted(p for p in Path(a.video).iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mkv"))
    t0 = time.time()
    for movie in movies:
        for name, legacy in VARIANTS.items():
            key = f"{movie.stem}/{name}"
            if key in done:
                continue
            if a.budget and (time.time() - t0) / 60.0 > a.budget:
                print("budget reached: run again to go on")
                return 0
            work = WORK / "flicker" / movie.stem / name
            work.mkdir(parents=True, exist_ok=True)
            meter = fl.Meter()
            n = 0
            for i, codes8 in enumerate(fl.frames(movie, 960)):
                png = work / f"f_{i:05d}.png"
                exr = work / f"f_{i:05d}.exr"
                cv2.imwrite(str(png), codes8[..., ::-1])
                render(a.cli, png, exr, GATED_CURVE, legacy, True)
                meter.add(codes8, nits(read_ap1(exr)))
                png.unlink()
                exr.unlink()
                n += 1
            p95, pixels = meter.p95()   # (95th percentile, pixels measured); None when nothing clips and holds still
            append(rows, {"key": key, "shot": movie.stem, "variant": name, "frames": n, "t_p95": p95, "pixels": pixels})
            shutil.rmtree(work, ignore_errors=True)
            print(f"{key}: {n} frames, T p95 {p95}", flush=True)
    print("flicker: done")
    return 0


def load(part: str) -> list:
    p = OUT / f"{part}.jsonl"
    return [json.loads(l) for l in p.read_text(encoding="utf-8").splitlines() if l.strip()] if p.is_file() else []


def cmd_report(a) -> int:
    out = {"registration": "configs/experiments/clipfill_composite_gain_1_5.json", "parts": {}}
    md = ["# Clip fill handover: gate parts (2)-(4)", ""]
    # (2) truth
    t = load("truth")
    for curve in CURVES:
        for kind in ("meridian", "moves"):
            diffs = {}
            for r in t:
                s = r.get("scores", {})
                b, f = s.get(f"{curve}/before", {}), s.get(f"{curve}/after", {})
                if r.get("kind") == kind and "pu_-3ev" in b and "pu_-3ev" in f:
                    diffs.setdefault(r["shot"], []).append(f["pu_-3ev"] - b["pu_-3ev"])
            if not diffs:
                continue
            mean, lo, hi = s10.cluster_bootstrap(diffs)
            gated = curve == GATED_CURVE and kind == "meridian"
            entry = {"frames": sum(len(v) for v in diffs.values()), "shots": len(diffs), "mean_db": round(mean, 4),
                     "ci95": [round(lo, 4), round(hi, 4)], "gated": gated}
            if gated:
                entry["pass"] = bool(lo > PU_LIMIT)
            out["parts"][f"truth/{curve}/{kind}"] = entry
            md.append(f"- truth, {curve}, {kind}: PU21 -3 EV after - before {mean:+.3f} dB [{lo:+.3f}, {hi:+.3f}] over "
                      f"{entry['frames']} frames, {entry['shots']} shots" + (f": {'PASS' if entry['pass'] else 'FAIL'} "
                                                                            f"(lower end > {PU_LIMIT})" if gated else " (reported)"))
    # (4) colour
    c = {(r["shot"], r["variant"]): r["summary"]["ranges"]["bright"] for r in load("colour")}
    ok = []
    for shot in COLOUR_SHOTS:
        b, f = c.get((shot, "before")), c.get((shot, "after"))
        if not b or not f or b.get("pass") is None or f.get("pass") is None:
            continue
        good = (abs(f["saturation_change"]) <= abs(b["saturation_change"]) + SAT_POINTS and
                f["hue_median_deg"] <= b["hue_median_deg"] + HUE_DEG)
        ok.append(good)
        out["parts"][f"colour/{shot}"] = {"before": b, "after": f, "pass": good}
        md.append(f"- colour, {shot}: bright saturation {b['saturation_change']:+.3f} -> {f['saturation_change']:+.3f}, "
                  f"hue median {b['hue_median_deg']:.2f} -> {f['hue_median_deg']:.2f} deg: {'PASS' if good else 'FAIL'}")
    # (3) flicker
    fr = {(r["shot"], r["variant"]): r["t_p95"] for r in load("flicker")}
    fok = []
    for shot in sorted({s for s, _ in fr}):
        b, f = fr.get((shot, "before")), fr.get((shot, "after"))
        if b is None or f is None:   # not run yet, or nothing on the shot clips and holds still
            continue
        good = f <= b + FLICKER_LIMIT
        fok.append(good)
        out["parts"][f"flicker/{shot}"] = {"before": b, "after": f, "pass": good}
        md.append(f"- flicker, {shot}: T p95 {b:.4f} -> {f:.4f}: {'PASS' if good else 'FAIL'}")
    gated_truth = out["parts"].get(f"truth/{GATED_CURVE}/meridian", {}).get("pass")
    flicker_runs = {r["shot"] for r in load("flicker") if r["variant"] == "after"} & \
                   {r["shot"] for r in load("flicker") if r["variant"] == "before"}
    complete = gated_truth is not None and len(ok) == len(COLOUR_SHOTS) and len(flicker_runs) >= 10
    verdict = ("PASS" if gated_truth and all(ok) and all(fok) else "FAIL") if complete else "INCOMPLETE"
    out["verdict_parts_2_4"] = verdict
    md += ["", f"Parts (2)-(4): **{verdict}**" + ("" if complete else
           f" (truth {'done' if gated_truth is not None else 'missing'}, colour {len(ok)}/3, flicker {len(flicker_runs)}/10 shots)")]
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "report.json").write_text(json.dumps(out, indent=1), encoding="utf-8")
    (OUT / "report.md").write_text("\n".join(md) + "\n", encoding="utf-8")
    print("\n".join(md))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("part", choices=["truth", "colour", "flicker", "report"])
    ap.add_argument("--cli", default=str(REPO / "build" / "native_gate_b" / "cli" / "Release" / "rudra-native.exe"))
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--budget", type=float, default=0.0, help="minutes, then stop (run again to go on)")
    ap.add_argument("--keep", action="store_true", help="keep the rendered masters")
    a = ap.parse_args(argv)
    if a.part != "report":
        a.cli = cli_path(a.cli)
    return {"truth": cmd_truth, "colour": cmd_colour, "flicker": cmd_flicker, "report": cmd_report}[a.part](a)


if __name__ == "__main__":
    raise SystemExit(main())
