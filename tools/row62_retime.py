#!/usr/bin/env python3
"""1.5 checklist row 62: is 04V's export really slower? A quiet re-time.

02V, 03V and 04V (same size, format and length: HEVC Main 10, 1920x1080, 97 frames) exported back to back by the
native CLI with the row 20 gate's settings (analytic master, lossless FFV1, static and bright holds on, the same grade),
in the order 04V, 02V, 03V, 04V, 02V. Each export's wall time and its own elapsed_seconds are recorded. Run on an idle
PC (no build, no tests, no other export, no GPU job): the 7-8 Dec logs showed the same shot from 369 s to 10,040 s
with other work running. Verdict (fixed before the run, Ahmed 9 Dec): 04V's median within 1.5x of 02V's median ->
not reproduced, the row closes.

    python tools/row62_retime.py --exe build\\native_gate_b\\cli\\Release\\rudra-native.exe
        -> reports/row62/retime.md / .json   (exports in G:\\rudra_training\\row62_retime, can be deleted after)
"""
from __future__ import annotations

import argparse
import json
import os
import statistics
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
import row20_flicker_native as rn  # noqa: E402

ORDER = ("04V", "02V", "03V", "04V", "02V")
LIMIT = 1.5


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True, type=Path)
    ap.add_argument("--video", default="D:\\video", type=Path)
    ap.add_argument("--work", default="G:\\rudra_training\\row62_retime", type=Path)
    ap.add_argument("--grade", default="G:\\rudra_training\\row20_flicker\\grade.json", type=Path)
    a = ap.parse_args(argv)
    a.work.mkdir(parents=True, exist_ok=True)
    rows = []
    for i, name in enumerate(ORDER):
        shot = a.video / f"{name}.mp4"
        out = a.work / f"{name}_run{i + 1}.mkv"
        side = Path(str(out) + ".json")
        for p in a.work.glob(out.name + "*"):
            p.unlink()
        cmd = [str(a.exe), "video", "-", str(shot), "--output", str(out), "--grade", str(a.grade), "--format", "ffv1rgb16",
               "--audio", "none", "--static-hold", "on", "--bright-hold", "on"] + rn.input_flags(shot)
        load = os.getloadavg()[0] if hasattr(os, "getloadavg") else None
        t0 = time.perf_counter()
        r = subprocess.run(cmd, capture_output=True, text=True)
        wall = time.perf_counter() - t0
        if r.returncode != 0 or not out.is_file():
            raise SystemExit(f"export failed ({name}): {(r.stderr or r.stdout)[-600:]}")
        el = json.loads(side.read_text(encoding="utf-8")).get("elapsed_seconds") if side.is_file() else None
        rows.append({"run": i + 1, "shot": name, "wall_s": round(wall, 1), "elapsed_s": round(el, 1) if el else None,
                     "load": load})
        print(f"run {i + 1}: {name} {wall:.0f} s", flush=True)
    med = {n: statistics.median([r["wall_s"] for r in rows if r["shot"] == n]) for n in ("02V", "03V", "04V")}
    ratio = med["04V"] / med["02V"]
    verdict = "not reproduced: row 62 closes" if ratio <= LIMIT else "04V is slower: find out why before closing row 62"
    L = ["# Row 62: quiet re-time of 04V against 02V and 03V", "",
         f"{time.strftime('%Y-%m-%d %H:%M')}; {a.exe.name}; row 20 gate settings; order {', '.join(ORDER)}.", "",
         "| run | shot | wall s | the export's own s |", "|---|---|---|---|"]
    L += [f"| {r['run']} | {r['shot']} | {r['wall_s']:.0f} | {r['elapsed_s']} |" for r in rows]
    L += ["", f"Medians: 02V {med['02V']:.0f} s, 03V {med['03V']:.0f} s, 04V {med['04V']:.0f} s. "
          f"04V / 02V = {ratio:.2f} (limit {LIMIT}).", "", f"**Verdict: {verdict}.**"]
    (REPO / "reports" / "row62").mkdir(parents=True, exist_ok=True)
    (REPO / "reports" / "row62" / "retime.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    (REPO / "reports" / "row62" / "retime.json").write_text(json.dumps({"rows": rows, "medians": med, "ratio": ratio,
                                                                          "verdict": verdict}, indent=1), encoding="utf-8")
    print("\n".join(L))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
