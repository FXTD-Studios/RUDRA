#!/usr/bin/env python3
"""1.5 checklist row 20: the flicker of the movies RUDRA really exports, not of a Python stand-in.

Every earlier T number (Step 10's reference, Step 15's gate, tools/row20_flicker_diagnose.py) metered a Python copy
of the analytic master frame by frame. The native movie export (native/video/src/convert.cpp) also runs the static
hold (core ShadowSmoother::hold_pixels, on by default): where a pixel holds still, the HDR's gain over the source is
held over time. This exports each check shot with the native CLI as the app's default analytic master (Source
BT.1886 shoulder, clean skies on), lossless PQ (--format ffv1rgb16, so no codec adds or hides flicker), once with the
static hold on (what ships) and once off, and meters the output with gate T (tools/step10_flicker.Meter: still
clipped pixels of the SDR, p95 of the change of log2 luminance).

    python tools/row20_flicker_native.py --exe build\\native_gate_b\\cli\\Release\\rudra-native.exe --video D:\\video
        -> reports/row20/native.md / .json   (exports in G:\\rudra_training\\row20_flicker, resumable)
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
from datetime import datetime
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
import step10_flicker as fl  # noqa: E402

OUT = REPO / "reports" / "row20"
GRADE = {"analytic": True, "source_curve": "bt1886_shoulder"}       # the app's default analytic master (clean skies on)
M1, M2, C1, C2, C3 = 2610 / 16384, 2523 / 4096 * 128, 3424 / 4096, 2413 / 4096 * 32, 2392 / 4096 * 32


def pq_to_nits(v: np.ndarray) -> np.ndarray:
    p = np.power(np.clip(v, 0, 1), 1 / M2)
    return 10000.0 * np.power(np.maximum(p - C1, 0) / (C2 - C3 * p), 1 / M1)


def hdr_frames(movie: Path, width: int, height: int):
    p = subprocess.Popen(["ffmpeg", "-v", "error", "-i", str(movie), "-vf", f"scale={width}:{height}:flags=area",
                          "-pix_fmt", "rgb48le", "-f", "rawvideo", "-"], stdout=subprocess.PIPE)
    n = width * height * 3 * 2
    while True:
        b = p.stdout.read(n)
        if len(b) < n:
            break
        yield pq_to_nits(np.frombuffer(b, np.uint16).reshape(height, width, 3).astype(np.float32) / 65535.0)
    p.wait()


def input_flags(shot: Path) -> list[str]:
    """7 Dec 2026: the colour a shot does not say, said for it as the app reads an untagged SDR movie: Rec.709 transfer
    and primaries (native/media/src/video_probe.cpp open_video_source_sdr), BT.709 matrix and limited range
    (native/media/src/aces_frames.cpp aces_video_args). The command line is strict and refuses such a movie: water.mp4
    carries no colour tag at all and stopped the first run. A shot that says all four gets no flag, as before."""
    r = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                        "stream=color_transfer,color_primaries,color_space,color_range", "-of", "json", str(shot)],
                       capture_output=True, text=True, check=True)
    s = json.loads(r.stdout)["streams"][0]
    flags = []
    for tag, flag, value in (("color_transfer", "--input-transfer", "rec709"), ("color_primaries", "--input-primaries", "rec709"),
                             ("color_space", "--input-matrix", "bt709"), ("color_range", "--input-range", "limited")):
        if s.get(tag) in (None, "", "unknown", "reserved"):
            flags += [flag, value]
    return flags


def export(exe: Path, shot: Path, out: Path, hold: str, grade: Path, fresh: bool = False) -> None:
    if out.is_file() and out.stat().st_size > 0 and not fresh:
        return
    # 7 Dec 2026: the CLI refuses to write over an export's sidecar and dynamic metadata files too (video/src/convert.cpp
    # video_sidecar_path, dynamic_metadata_paths): an export made again replaces them with it.
    for p in [out, Path(str(out) + ".json")] + [out.parent / (out.name + s) for s in
              ("_hdr10plus.json", "_dovi_generate.json", "_hdr_analysis.json", "_hdr10plus_scenes.json")]:
        p.unlink(missing_ok=True)
    cmd = [str(exe), "video", "-", str(shot), "--output", str(out), "--grade", str(grade), "--format", "ffv1rgb16",
           "--audio", "none", "--static-hold", hold] + input_flags(shot)
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0 or not out.is_file():
        out.unlink(missing_ok=True)
        said = (r.stderr or r.stdout)[-800:].strip()
        if not said:   # 7 Dec 2026: the program did not start (0xC0000135: a DLL it needs is not on the PATH) or died silently
            said = f"{exe.name} exited {r.returncode} (0x{r.returncode & 0xFFFFFFFF:08X}) and said nothing"
            if r.returncode & 0xFFFFFFFF == 0xC0000135:
                said += ": a DLL it needs (OpenCV, OpenColorIO) is not on the PATH"
        raise SystemExit(f"export failed ({shot.name}, hold {hold}): {said}")


def meter(src: Path, hdr: Path, width: int) -> dict:
    sdr = list(fl.frames(src, width))
    h = sdr[0].shape[0]
    m = fl.Meter()
    n = 0
    for f, y in zip(sdr, hdr_frames(hdr, width, h)):
        m.add(f, y)
        n += 1
    p, px = m.p95()
    return {"t_p95_stops": p, "pixels": px, "frames": n, "pass": None if p is None else p < fl.LIMIT}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", required=True, type=Path)
    ap.add_argument("--video", default="D:\\video", type=Path)
    ap.add_argument("--work", default="G:\\rudra_training\\row20_flicker", type=Path)
    ap.add_argument("--width", type=int, default=960)
    ap.add_argument("--fresh", action="store_true",
                    help="export every movie again with this CLI, instead of reusing the ones in --work")
    a = ap.parse_args(argv)
    a.work.mkdir(parents=True, exist_ok=True)
    OUT.mkdir(parents=True, exist_ok=True)
    grade = a.work / "grade.json"
    grade.write_text(json.dumps(GRADE), encoding="utf-8")
    built = a.exe.stat().st_mtime
    day = lambda t: datetime.fromtimestamp(t).strftime("%d %b %H:%M")
    rows = []
    for shot in sorted((p for p in a.video.iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mxf")), key=lambda p: p.name.lower()):
        row = {"shot": shot.name, "assumed": input_flags(shot)}
        for hold in ("on", "off"):
            out = a.work / f"{shot.stem}_hold_{hold}.mkv"
            export(a.exe, shot, out, hold, grade, a.fresh)
            row[f"hold_{hold}"] = meter(shot, out, a.width)
            # 7 Dec 2026: an export kept from an earlier run is another build's picture: said, not passed off as this one's
            row[f"hold_{hold}"]["exported"] = day(out.stat().st_mtime)
            row[f"hold_{hold}"]["older_than_cli"] = out.stat().st_mtime < built
        print(shot.name, row["hold_on"]["t_p95_stops"], row["hold_off"]["t_p95_stops"], flush=True)
        rows.append(row)
    (OUT / "native.json").write_text(json.dumps({"grade": GRADE, "format": "ffv1rgb16 (lossless PQ)", "cli": str(a.exe),
                                                 "cli_built": day(built), "rows": rows}, indent=1))
    f3 = lambda r: "-" if r["t_p95_stops"] is None else f"{r['t_p95_stops']:.3f}{'' if r['pass'] else ' over'}"
    L = ["# Row 20: gate T on the movies RUDRA exports (native CLI, default analytic master, lossless PQ)", "",
         f"CLI built {day(built)}.", "",
         "| shot | static hold on (ships) | static hold off | exported |", "|---|---|---|---|"]
    L += [f"| {r['shot']} | {f3(r['hold_on'])} | {f3(r['hold_off'])} | {r['hold_on']['exported']}"
          f"{' (before this CLI)' if r['hold_on']['older_than_cli'] or r['hold_off']['older_than_cli'] else ''} |" for r in rows]
    over = [r["shot"] for r in rows if r["hold_on"]["pass"] is False]
    L += ["", f"Shots over 0.10 stop as shipped: {', '.join(over) if over else 'none'}."]
    old = [r["shot"] for r in rows if r["hold_on"]["older_than_cli"] or r["hold_off"]["older_than_cli"]]
    if old:
        L += ["", f"Exports made before this CLI was built, reused from {a.work}: {', '.join(old)}. They show an earlier "
                  "build's picture; run again with --fresh for this build's."]
    assumed = [f"{r['shot']} ({' '.join(r['assumed'])})" for r in rows if r["assumed"]]
    if assumed:
        L += ["", "Shots that do not say their colour, read as the app reads an untagged SDR movie: " + "; ".join(assumed) + "."]
    (OUT / "native.md").write_text("\n".join(L) + "\n")
    print("\n".join(L))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
