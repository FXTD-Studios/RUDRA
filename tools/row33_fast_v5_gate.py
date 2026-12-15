#!/usr/bin/env python3
"""RUDRA 1.5 checklist row 33 (Step 21): fast v5 mode, AI fill v5 at 8 Euler steps, against v5 at 20 UniPC steps
(what 1.5 ships). Registered in configs/experiments/row33_fast_v5_euler8_1_5.json before any fill at 8 Euler steps;
the gates run in order and stop at the first that fails.

    python tools/row33_fast_v5_gate.py fill --variants euler8 --shots 09V      # gate 1's fill
    python tools/row33_fast_v5_gate.py check --stage 1                          # gate 1: 09V's stripes and flicker
    python tools/row33_fast_v5_gate.py fill --variants euler8,unipc20           # the ten shots, the two alternating
    python tools/row33_fast_v5_gate.py check --stage 2                          # gates 2 to 4
    python tools/row33_fast_v5_gate.py prepare5                                 # gate 5's frames, before any fill
    python tools/genfill_gate4.py ... --steps 20 --solver unipc --preroll 0     # 5 reference frames again (recheck)
    python tools/row33_fast_v5_gate.py recheck                                  # 0: the 1-3 Dec reference reproduces
    python tools/genfill_gate4.py ... --steps 8 --solver euler --preroll 0      # gate 5's fills
    python tools/row33_fast_v5_gate.py meridian [--reference <gate4 run>]       # gate 5

tmp/ROW33_FAST_V5_GATE_1_5.cmd runs them in this order and stops at the first gate that fails.

The ten check shots are Step 21's (tools/profile_genfill_1_5.py): the first 58 frames of each (two windows), the
analytic masters it made on 6 Dec in D:/rudra_step21_profile/<shot>/master. Both variants fill the same masters
exactly as that tool does (the app's v5 arguments, pipelined, memory mode 'auto', RUDRA_GENFILL_PROFILE=1), into
<shot>/row33_euler8 and <shot>/row33_unipc20; only --steps and --solver differ.

Exit codes: 0 the stage passed, 2 it failed (stop: the registration's fallback applies), 1 something went wrong.
Writes reports/row33/gate.json and gate.md (each stage adds its part).
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
import profile_genfill_1_5 as prof  # noqa: E402  (Step 21's shots, masters and the app's fill arguments)

OUT = REPO / "reports" / "row33"
REGISTRATION = REPO / "configs" / "experiments" / "row33_fast_v5_euler8_1_5.json"
VARIANTS = {"euler8": {"steps": 8, "solver": "euler"}, "unipc20": {"steps": 20, "solver": "unipc"}}
CANDIDATE, REFERENCE = "euler8", "unipc20"
FIRST_SHOT = "09V"
STRIPES_LIMIT, FLICKER_LIMIT = 0.03, 0.10          # stop, EV: run.py's own meters' limits
STRIPES_SLACK, FLICKER_SLACK = 0.005, 0.01         # where v5 at 20 steps is itself over the limit
SPEED_CUT = 0.15                                   # the fast mode's wall time at least 15 % below v5 at 20 steps
MERIDIAN_FLOOR_DB = -0.60                          # gate 5: the interval's lower end above this
GATE4_REFERENCE = REPO / "reports" / "genfill_gate4_v5_20steps"          # 1-3 Dec, 99 Meridian frames
GATE4_REFRESHED = REPO / "reports" / "genfill_gate4_v5_20steps_row33"    # filled again if the recheck differs
GATE4_RECHECK = REPO / "reports" / "genfill_gate4_v5_20steps_recheck"
GATE4_CANDIDATE = REPO / "reports" / "genfill_gate4_v5_euler8"
RECHECK = 5
BOOT_DRAWS, BOOT_SEED = 20000, 20261208
GENERATED = "rudra.generated"


# ------------------------------------------------------------------------------------------------- the rules
def meter_ok(fast: float | None, ref: float | None, limit: float, slack: float) -> bool | None:
    """A shot's meter for the fast mode against v5 at 20 steps. None: the meter has nothing to measure on this shot
    (the stripe meter needs frames with a wide enough region). Where v5 is within the limit, the fast mode must be
    too; where v5 is over it, the fast mode may be at most `slack` above v5."""
    if fast is None and ref is None:
        return None
    if fast is None:
        return True                                   # nothing left to measure: no stripes, no flicker to count
    bound = limit if (ref is None or ref <= limit) else ref + slack
    return float(fast) <= bound + 1e-12


def speed_ok(fast_wall: float, ref_wall: float) -> bool:
    return fast_wall <= (1.0 - SPEED_CUT) * ref_wall


def outside_changed(master: dict, filled: dict, generated: np.ndarray | None) -> int:
    """Pixels the fill did not generate (rudra.generated 0) whose R, G or B is not the master's, bit for bit."""
    keep = np.ones(master["R"].shape, bool) if generated is None else (generated == 0)
    bad = np.zeros(keep.shape, bool)
    for c in "RGB":
        a, b = np.ascontiguousarray(master[c]), np.ascontiguousarray(filled[c])
        if a.shape != b.shape or a.dtype != b.dtype:
            return int(keep.sum())                    # a frame that is not the master's shape: all of it counts
        u = np.dtype(f"u{a.dtype.itemsize}")
        bad |= a.view(u) != b.view(u)
    return int((bad & keep).sum())


def paired_bootstrap(diffs: dict, draws: int = BOOT_DRAWS, seed: int = BOOT_SEED) -> tuple[float, float, float]:
    """tools/step10_baselines.cluster_bootstrap, with this registration's seed: whole shots resampled."""
    shots = [np.asarray(v, np.float64) for v in diffs.values() if len(v)]
    sums = np.array([v.sum() for v in shots])
    counts = np.array([v.size for v in shots], np.float64)
    mean = float(sums.sum() / counts.sum())
    rng = np.random.default_rng(seed)
    pick = rng.integers(0, len(shots), size=(draws, len(shots)))
    means = sums[pick].sum(1) / counts[pick].sum(1)
    return mean, float(np.percentile(means, 2.5)), float(np.percentile(means, 97.5))


# ------------------------------------------------------------------------------------------------- the fills
def fill_dir(shot: str, variant: str) -> Path:
    return prof.WORK / shot / f"row33_{variant}"


def fill_args(shot: str, variant: str) -> list[str]:
    args = prof.fill_args(shot, prof.BASE, prof.LORA)
    args[args.index("--out") + 1] = str(fill_dir(shot, variant))
    args[args.index("--steps") + 1] = str(VARIANTS[variant]["steps"])
    return args + ["--solver", VARIANTS[variant]["solver"]]


def gpu_state() -> tuple[str, list[str]]:
    smi = shutil.which("nvidia-smi") or r"C:\Windows\System32\nvidia-smi.exe"
    try:
        g = subprocess.run([smi, "--query-gpu=name,utilization.gpu,memory.used,memory.total", "--format=csv,noheader"],
                           capture_output=True, text=True, timeout=15).stdout.strip()
        apps = subprocess.run([smi, "--query-compute-apps=pid,process_name", "--format=csv,noheader"],
                              capture_output=True, text=True, timeout=15).stdout.splitlines()
    except (OSError, subprocess.SubprocessError):
        return "nvidia-smi not found", []
    return g, [a for a in apps if "python" in a.lower() or "rudra" in a.lower()]


def fill(variants: list[str], shots: list[str]) -> int:
    for shot in shots:
        if not (prof.WORK / shot / "master").is_dir():
            print(f"{shot}: no master at {prof.WORK / shot / 'master'} (tools/profile_genfill_1_5.py prepare)")
            return 1
    env = dict(os.environ, RUDRA_GENFILL_PROFILE="1", PYTHONPATH=str(REPO))
    for shot in shots:                                 # the two variants alternate shot by shot: same machine state
        for v in variants:
            d = fill_dir(shot, v)
            if (d / "genfill.json").exists():
                print(f"{shot} {v}: filled already", flush=True)
                continue
            g, busy = gpu_state()
            if busy:
                print(f"{shot} {v}: another program is on the GPU; close it and run again:\n  " + "\n  ".join(busy))
                return 1
            if d.exists():
                shutil.rmtree(d)                       # a fill cut short: start it again
            log = prof.WORK / shot / f"row33_{v}.log"
            t0 = time.time()
            with open(log, "w", encoding="utf-8") as f:
                r = subprocess.run([sys.executable, *fill_args(shot, v)], cwd=REPO, env=env, stdout=f,
                                   stderr=subprocess.STDOUT)
            wall = time.time() - t0
            (prof.WORK / shot / f"row33_{v}.json").write_text(
                json.dumps({"wall_s": wall, "exit": r.returncode, "gpu_before": g, **VARIANTS[v]}), encoding="utf-8")
            if r.returncode != 0:
                print(f"{shot} {v}: the fill failed (exit {r.returncode}); see {log}")
                return 1
            print(f"{shot} {v}: filled in {wall / 60:.1f} min", flush=True)
    return 0


# ------------------------------------------------------------------------------------------------- the checks
def stats(shot: str, variant: str) -> dict | None:
    gj = fill_dir(shot, variant) / "genfill.json"
    if not gj.exists():
        return None
    g = json.loads(gj.read_text(encoding="utf-8"))
    st = g.get("stats", g)
    w = prof.WORK / shot / f"row33_{variant}.json"
    st["wall_s"] = json.loads(w.read_text())["wall_s"] if w.exists() else st.get("seconds")
    return st


def read_exr(path: Path) -> dict:
    import OpenEXR
    with OpenEXR.File(str(path), separate_channels=True) as f:
        return {k: np.array(c.pixels) for k, c in f.channels().items()}


def outside_check(shot: str, variant: str) -> dict:
    from rudra.genfill.run import mask_file
    masters = sorted((prof.WORK / shot / "master").glob("f.*.exr"))
    bad, frames, missing = 0, 0, []
    for m in masters:
        f = fill_dir(shot, variant) / m.name
        if not f.exists():
            missing.append(m.name)
            continue
        filled = read_exr(f)
        side = mask_file(f)
        gen = read_exr(side).get(GENERATED) if side.exists() else filled.get(GENERATED)
        bad += outside_changed(read_exr(m), filled, gen)
        frames += 1
    return {"frames": frames, "missing": missing, "pixels_changed_outside": bad}


def load_report() -> dict:
    p = OUT / "gate.json"
    return json.loads(p.read_text(encoding="utf-8")) if p.exists() else {}


def save_report(rep: dict) -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "gate.json").write_text(json.dumps(rep, indent=1), encoding="utf-8")
    L = ["# Row 33: fast v5 mode (8 Euler steps) against v5 at 20 steps", "",
         "Registered: configs/experiments/row33_fast_v5_euler8_1_5.json. The gates run in order and stop at the "
         "first that fails.", ""]
    s1 = rep.get("stage1")
    if s1:
        L += [f"## Gate 1, {FIRST_SHOT} first: **{s1['verdict']}**", "",
              f"Stripes {s1['stripes']} stop (limit {STRIPES_LIMIT}; v5 at 20 steps on 6 Dec: {s1.get('stripes_v5_6dec')}), "
              f"flicker p95 {s1['flicker']} EV (limit {FLICKER_LIMIT}). Fill {s1['wall_s'] / 60:.1f} min.", ""]
    s2 = rep.get("stage2")
    if s2:
        L += [f"## Gates 2 to 4, the ten shots: **{s2['verdict']}**", "",
              "| Shot | stripes 8 Euler | stripes 20 UniPC | flicker 8 Euler | flicker 20 UniPC | outside the mask | wall 8 / 20 (min) |",
              "| --- | ---: | ---: | ---: | ---: | ---: | ---: |"]
        for r in s2["shots"]:
            dash = lambda x: "-" if x is None else x
            L.append(f"| {r['shot']} | {dash(r['stripes_fast'])} | {dash(r['stripes_ref'])} | {dash(r['flicker_fast'])} | {dash(r['flicker_ref'])} | "
                     f"{r['outside']['pixels_changed_outside']} px | {r['wall_fast'] / 60:.1f} / {r['wall_ref'] / 60:.1f} |")
        L += ["", f"Gate 2 (stripes and flicker, no shot worse): **{s2['gate2']}**. "
              f"Gate 3 (nothing outside the mask): **{s2['gate3']}**. "
              f"Gate 4 (speed): **{s2['gate4']}**, {s2['wall_fast_total'] / 60:.1f} against {s2['wall_ref_total'] / 60:.1f} min "
              f"({100 * (1 - s2['wall_fast_total'] / max(s2['wall_ref_total'], 1e-9)):.0f} % less; at least {100 * SPEED_CUT:.0f} %).", ""]
    s5 = rep.get("stage5")
    if s5:
        L += [f"## Gate 5, Meridian against v5 at 20 steps: **{s5['verdict']}**", "",
              f"{s5['frames']} frames, {s5['shots']} shots, paired by frame: 8 Euler minus 20 UniPC, PU21-PSNR at -3 EV "
              f"in the clipped region, {s5['mean_db']:+.2f} dB [{s5['ci95'][0]:+.2f}, {s5['ci95'][1]:+.2f}] "
              f"(lower end above {MERIDIAN_FLOOR_DB:+.2f} to pass). Reported: 0 EV {s5['other_evs'].get('pu_+0ev', float('nan')):+.2f}, "
              f"+3 EV {s5['other_evs'].get('pu_+3ev', float('nan')):+.2f} dB; median fill {s5['fill_seconds_median']} s "
              f"against {s5['fill_seconds_median_v5']} s a clip.", ""]
    L += [f"**Verdict: {rep.get('verdict', 'running')}**"]
    (OUT / "gate.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))


def r4(x):
    return None if x is None else round(float(x), 4)


def check(stage: int) -> int:
    rep = load_report()
    if stage == 1:
        st = stats(FIRST_SHOT, CANDIDATE)
        if st is None:
            print(f"{FIRST_SHOT}: not filled at 8 Euler steps yet")
            return 1
        ref6 = json.loads((prof.WORK / FIRST_SHOT / "fill" / "genfill.json").read_text())
        ref6 = ref6.get("stats", ref6)
        s_ok = meter_ok(st.get("fill_stripes_max_stops"), ref6.get("fill_stripes_max_stops"), STRIPES_LIMIT, STRIPES_SLACK)
        f_ok = meter_ok(st.get("fill_flicker_p95_ev"), ref6.get("fill_flicker_p95_ev"), FLICKER_LIMIT, FLICKER_SLACK)
        verdict = "PASS" if s_ok is not False and f_ok is not False else "FAIL"
        rep["stage1"] = {"shot": FIRST_SHOT, "stripes": r4(st.get("fill_stripes_max_stops")),
                         "stripes_frames": st.get("fill_stripes_frames"), "flicker": r4(st.get("fill_flicker_p95_ev")),
                         "stripes_v5_6dec": r4(ref6.get("fill_stripes_max_stops")), "wall_s": st["wall_s"],
                         "model_parts": st.get("model_parts_seconds"), "verdict": verdict}
        rep["verdict"] = "FAIL at gate 1" if verdict == "FAIL" else "running"
        save_report(rep)
        return 0 if verdict == "PASS" else 2
    if stage == 2:
        rows, g2, g3 = [], True, True
        for shot in prof.SHOTS:
            a, b = stats(shot, CANDIDATE), stats(shot, REFERENCE)
            if a is None or b is None:
                print(f"{shot}: not filled with both variants yet")
                return 1
            so = meter_ok(a.get("fill_stripes_max_stops"), b.get("fill_stripes_max_stops"), STRIPES_LIMIT, STRIPES_SLACK)
            fo = meter_ok(a.get("fill_flicker_p95_ev"), b.get("fill_flicker_p95_ev"), FLICKER_LIMIT, FLICKER_SLACK)
            oc = outside_check(shot, CANDIDATE)
            g2 &= so is not False and fo is not False
            g3 &= oc["pixels_changed_outside"] == 0 and not oc["missing"]
            rows.append({"shot": shot, "stripes_fast": r4(a.get("fill_stripes_max_stops")),
                         "stripes_ref": r4(b.get("fill_stripes_max_stops")), "stripes_ok": so,
                         "flicker_fast": r4(a.get("fill_flicker_p95_ev")), "flicker_ref": r4(b.get("fill_flicker_p95_ev")),
                         "flicker_ok": fo, "outside": oc, "wall_fast": a["wall_s"], "wall_ref": b["wall_s"],
                         "parts_fast": a.get("timing_seconds"), "parts_ref": b.get("timing_seconds"),
                         "model_parts_fast": a.get("model_parts_seconds"), "model_parts_ref": b.get("model_parts_seconds")})
        wf, wr = sum(r["wall_fast"] for r in rows), sum(r["wall_ref"] for r in rows)
        g4 = speed_ok(wf, wr)
        verdict = "PASS" if g2 and g3 and g4 else "FAIL"
        rep["stage2"] = {"shots": rows, "gate2": "PASS" if g2 else "FAIL", "gate3": "PASS" if g3 else "FAIL",
                         "gate4": "PASS" if g4 else "FAIL", "wall_fast_total": wf, "wall_ref_total": wr, "verdict": verdict}
        rep["verdict"] = ("FAIL at gate " + ("2" if not g2 else "3" if not g3 else "4")) if verdict == "FAIL" else "running"
        save_report(rep)
        return 0 if verdict == "PASS" else 2
    print("stage is 1 or 2 (gate 5 is 'meridian')")
    return 1


def gate4_rows(d: Path) -> dict:
    return {x["asset_id"]: x for x in (json.loads(l) for l in (d / "rows.jsonl").read_text().splitlines() if l.strip())
            if x["kind"] == "meridian"}


def prepare5() -> int:
    """Gate 5's folders before any fill: the candidate scores exactly the reference's frames (its selection.json),
    and a recheck folder holds the reference's first RECHECK Meridian frames, filled again at 20 steps with today's
    code, to show the 1-3 Dec reference still reproduces before it is paired with today's 8-step fills."""
    sel = json.loads((GATE4_REFERENCE / "selection.json").read_text())
    GATE4_CANDIDATE.mkdir(parents=True, exist_ok=True)
    if not (GATE4_CANDIDATE / "selection.json").exists():
        (GATE4_CANDIDATE / "selection.json").write_text(json.dumps(sel, indent=1))
    GATE4_RECHECK.mkdir(parents=True, exist_ok=True)
    if not (GATE4_RECHECK / "selection.json").exists():
        done = gate4_rows(GATE4_REFERENCE)
        first = [x for x in sel if x["kind"] == "meridian" and "filled" in done.get(x["asset_id"], {})][:RECHECK]
        (GATE4_RECHECK / "selection.json").write_text(json.dumps(first, indent=1))
    return 0


def recheck() -> int:
    """0: today's code fills the recheck frames to the reference's scores (within 1e-6 dB); 3: it does not, so the
    whole reference is filled again (the launcher) and gate 5 pairs with that."""
    a, b = gate4_rows(GATE4_RECHECK), gate4_rows(GATE4_REFERENCE)
    worst = 0.0
    for i, x in a.items():
        for part in ("master", "filled"):
            for k, v in x.get(part, {}).items():
                if k.startswith("pu_") and v == v:
                    worst = max(worst, abs(v - b[i][part][k]))
    rep = load_report()
    rep["reference_recheck"] = {"frames": len(a), "largest_difference_db": worst, "reproduces": len(a) > 0 and worst < 1e-6}
    save_report(rep)
    print(f"the 1-3 Dec v5 reference, {len(a)} frames filled again: largest difference {worst:.2e} dB")
    return 0 if rep["reference_recheck"]["reproduces"] else 3


def meridian(reference: Path) -> int:
    rep = load_report()
    ra, rb = GATE4_CANDIDATE / "run.json", reference / "run.json"
    if not ra.exists() or not rb.exists():
        print("gate 5: run tools/genfill_gate4.py for 8 Euler steps first (the launcher does)")
        return 1
    a, b = json.loads(ra.read_text()), json.loads(rb.read_text())
    same = ("app_v5", "region_code", "min_region_px", "frames", "evs", "gated_ev", "set_sha256", "lora_sha256")
    diff = [k for k in same if a.get(k) != b.get(k)]
    if diff or (a["steps"], a["solver"], a["preroll"], a["fast_low"]) != (8, "euler", 0, False):
        print(f"gate 5: the two gate4 runs differ in more than the steps: {diff or 'the candidate is not 8 Euler steps, no preroll'}")
        return 1
    key = "pu_-3ev"
    fa = {i: x for i, x in gate4_rows(GATE4_CANDIDATE).items() if "filled" in x}
    fb = {i: x for i, x in gate4_rows(reference).items() if "filled" in x}
    sel = [x["asset_id"] for x in json.loads((reference / "selection.json").read_text()) if x["kind"] == "meridian"]
    scored_ref = [i for i in sel if i in fb]
    if any(i not in fa for i in scored_ref):
        print(f"gate 5: 8 Euler steps has {sum(i in fa for i in scored_ref)} of v5's {len(scored_ref)} frames: run gate4 again")
        return 1
    diffs, other = {}, {"pu_+0ev": [], "pu_+3ev": []}
    for i in scored_ref:
        diffs.setdefault(fb[i]["shot"], []).append(fa[i]["filled"][key] - fb[i]["filled"][key])
        for k in other:
            if k in fa[i]["filled"] and k in fb[i]["filled"]:
                other[k].append(fa[i]["filled"][k] - fb[i]["filled"][k])
    mean, lo, hi = paired_bootstrap(diffs)
    verdict = "PASS" if lo > MERIDIAN_FLOOR_DB else "FAIL"
    rep["stage5"] = {"reference": os.path.relpath(reference, REPO), "frames": len(scored_ref), "shots": len(diffs),
                     "mean_db": mean, "ci95": [lo, hi],
                     "other_evs": {k: float(np.nanmean(v)) if v else float("nan") for k, v in other.items()},
                     "fill_seconds_median": float(np.median([fa[i]["fill_seconds"] for i in scored_ref])),
                     "fill_seconds_median_v5": float(np.median([fb[i]["fill_seconds"] for i in scored_ref])),
                     "verdict": verdict}
    rep["verdict"] = "PASS: every gate" if verdict == "PASS" and rep.get("stage2", {}).get("verdict") == "PASS" \
        else ("FAIL at gate 5" if verdict == "FAIL" else "gate 5 passed; gates 1 to 4 not all passed")
    save_report(rep)
    return 0 if verdict == "PASS" else 2


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("part", choices=("fill", "check", "prepare5", "recheck", "meridian"))
    ap.add_argument("--variants", default="euler8,unipc20")
    ap.add_argument("--shots", default=",".join(prof.SHOTS))
    ap.add_argument("--stage", type=int, default=1)
    ap.add_argument("--reference", default=str(GATE4_REFERENCE), help="gate 5: the v5 at 20 steps gate4 run to pair with")
    a = ap.parse_args(argv)
    if not REGISTRATION.exists() or "approved" not in json.loads(REGISTRATION.read_text(encoding="utf-8")):
        print(f"{REGISTRATION.name} has no approval yet: nothing is filled or scored before it")
        return 1
    if a.part == "fill":
        v = [x for x in a.variants.split(",") if x]
        if any(x not in VARIANTS for x in v):
            print(f"variants are {', '.join(VARIANTS)}")
            return 1
        return fill(v, [s for s in a.shots.split(",") if s])
    if a.part == "check":
        return check(a.stage)
    if a.part == "prepare5":
        return prepare5()
    if a.part == "recheck":
        return recheck()
    ref = Path(a.reference)
    return meridian(ref if ref.is_absolute() else REPO / ref)


if __name__ == "__main__":
    raise SystemExit(main())
