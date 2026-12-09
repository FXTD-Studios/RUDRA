#!/usr/bin/env python3
"""1.5 checklist row 20, the gate (configs/experiments/row20_bright_still_hold_1_5.json).

The ten check shots exported again by the native CLI as the 'before' was (tools/row20_flicker_native.py: the app's
default analytic master, lossless PQ, static hold on), now with bright still pixels held too (--bright-hold on),
metered with the same gate T, and judged by the registration's parts:
  (1) gate T under 0.10 stop on every shot;
  (2) no shot up by more than 0.01 stop against the before (reports/row20/native.json, the static hold on); a shot over
      it needs row 24's noise check before a verdict.
Each export's report must say bright_hold "on", or the run stops (the CLI did not take the switch).

    python tools/row20_gate.py --exe build\\native_gate_b\\cli\\Release\\rudra-native.exe --video D:\\video
        -> reports/row20/gate.md / .json   (exports: G:\\rudra_training\\row20_flicker\\<shot>_bright_on.mkv)
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
from datetime import datetime
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
import row20_flicker_native as rn  # noqa: E402
import step10_flicker as fl  # noqa: E402

OUT = REPO / "reports" / "row20"
RISE = 0.01
SIDECARS = ("_hdr10plus.json", "_dovi_generate.json", "_hdr_analysis.json", "_hdr10plus_scenes.json")


def export_bright(exe: Path, shot: Path, out: Path, grade: Path) -> None:
    """One export with the static hold and the bright still hold on, made fresh (the old one and its sidecars go)."""
    sidecar = Path(str(out) + ".json")
    for p in [out, sidecar] + [out.parent / (out.name + s) for s in SIDECARS]:
        p.unlink(missing_ok=True)
    cmd = [str(exe), "video", "-", str(shot), "--output", str(out), "--grade", str(grade), "--format", "ffv1rgb16",
           "--audio", "none", "--static-hold", "on", "--bright-hold", "on"] + rn.input_flags(shot)
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0 or not out.is_file():
        out.unlink(missing_ok=True)
        said = (r.stderr or r.stdout)[-800:].strip() or f"{exe.name} exited {r.returncode} (0x{r.returncode & 0xFFFFFFFF:08X})"
        raise SystemExit(f"export failed ({shot.name}, bright hold on): {said}")
    report = json.loads(sidecar.read_text(encoding="utf-8")) if sidecar.is_file() else {}
    if report.get("bright_hold") != "on":
        raise SystemExit(f"{shot.name}: the export's report does not say bright_hold on ({sidecar}): stop and look into it before going on")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", required=True, type=Path)
    ap.add_argument("--video", default="D:\\video", type=Path)
    ap.add_argument("--work", default="G:\\rudra_training\\row20_flicker", type=Path)
    ap.add_argument("--width", type=int, default=960)
    a = ap.parse_args(argv)
    before_file = OUT / "native.json"
    before = json.loads(before_file.read_text(encoding="utf-8"))
    before_on = {r["shot"]: r["hold_on"]["t_p95_stops"] for r in before["rows"]}
    a.work.mkdir(parents=True, exist_ok=True)
    grade = a.work / "grade.json"
    grade.write_text(json.dumps(rn.GRADE), encoding="utf-8")
    day = lambda t: datetime.fromtimestamp(t).strftime("%d %b %H:%M")
    shots = sorted((p for p in a.video.iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mxf")), key=lambda p: p.name.lower())
    if {p.name for p in shots} != set(before_on):
        raise SystemExit(f"{a.video} does not hold the shots the before measured: {sorted(before_on)}")
    rows = []
    for shot in shots:
        out = a.work / f"{shot.stem}_bright_on.mkv"
        export_bright(a.exe, shot, out, grade)
        m = rn.meter(shot, out, a.width)
        t0, t1 = before_on[shot.name], m["t_p95_stops"]
        rise = None if t0 is None or t1 is None else t1 - t0
        rows.append({"shot": shot.name, "before": t0, "after": t1, "rise": rise, "pixels": m["pixels"],
                     "frames": m["frames"], "under_limit": t1 is not None and t1 < fl.LIMIT,
                     "rise_over": rise is not None and rise > RISE + 1e-9, "exported": day(out.stat().st_mtime)})
        print(shot.name, t0, "->", t1, flush=True)
    part1 = all(r["under_limit"] for r in rows)
    noisy = [r["shot"] for r in rows if r["rise_over"]]
    verdict = "FAIL" if not part1 else ("NOISE CHECK NEEDED" if noisy else "PASS")
    result = {"registration": "configs/experiments/row20_bright_still_hold_1_5.json", "cli": str(a.exe),
              "cli_built": day(a.exe.stat().st_mtime), "before": str(before_file.relative_to(REPO)),
              "before_cli_built": before.get("cli_built"), "limit_stops": fl.LIMIT, "rise_limit_stops": RISE,
              "part1_all_under_limit": part1, "part2_rise_over": noisy, "verdict": verdict, "rows": rows}
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "gate.json").write_text(json.dumps(result, indent=1), encoding="utf-8")
    f3 = lambda v: "-" if v is None else f"{v:.3f}"
    L = ["# Row 20 gate: the static hold on bright still pixels (configs/experiments/row20_bright_still_hold_1_5.json)", "",
         f"Before: {result['before']} (CLI built {result['before_cli_built']}), the static hold on as shipped. "
         f"After: CLI built {result['cli_built']}, --static-hold on --bright-hold on. Gate T p95 in stops, limit {fl.LIMIT}.", "",
         "| shot | before | after | change | under 0.10 |", "|---|---|---|---|---|"]
    s3 = lambda v: "-" if v is None else f"{v:+.3f}"
    L += [f"| {r['shot']} | {f3(r['before'])} | {f3(r['after'])} | {s3(r['rise'])}"
          f"{' (over +0.01: noise check)' if r['rise_over'] else ''} | {'yes' if r['under_limit'] else 'NO'} |" for r in rows]
    L += ["", f"Part 1, every shot under {fl.LIMIT}: {'PASS' if part1 else 'FAIL'}.",
          f"Part 2, no shot up more than {RISE}: " + ("PASS." if not noisy else "these need row 24's noise check: " + ", ".join(noisy) + "."),
          "", f"Verdict (parts 1 and 2): {verdict}. Parts 3 to 5 are the unit tests, the GPU parity and the Windows test run."]
    (OUT / "gate.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
