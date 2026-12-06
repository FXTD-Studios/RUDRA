#!/usr/bin/env python3
"""1.5 Step 6c: find which stage of the analytic engine makes 09V's residual purple specks.

1.2.7 removed 09V's purple blotches in the doorway; specks remain (315 to 2,844 px a frame, source codes about
251/255/255: near white with red just under the clip), and they do not come from clip-fill stage 1. This renders the
analytic master of a few 09V frames once as the app does (BT.1886, every stage on) and once with each stage turned off
or changed alone, and counts the specks in each, so the stage whose removal clears them stands out.

A speck: a pixel the source holds near white with red under green and blue (min(G, B) >= 253, R 240-253 of 255) whose
master turned purple (green under both red and blue by 3 % or more, in linear Rec.709, above 0.5 x diffuse white).

    .venv\\Scripts\\python.exe tools\\bisect_09v_specks.py [--movie D:\\video\\09V.mp4] [--frames 1,30,60,90]
        [--cli build\\native_gate_b\\cli\\Release\\rudra-native.exe] [--out bench\\specks_09v]

Needs ffmpeg and OpenEXR (the .venv's). CPU only (the analytic master runs no model). Writes
reports/specks_09v_bisect.md and .json, and for each frame the base's speck map (bench/specks_09v/<frame>_specks.png).
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]

BASE = {"analytic": True, "source_curve": "bt1886", "own_codes": True, "container": "rec709", "exr_half": False,
        "recovery_mode": "all", "strength": 1.0, "preserve_outside": True, "anchor": True, "carry_chroma": True,
        "settle_grain": True, "clip_fill": True, "highlight_detail": 1.0, "lossy_source": True}
# One change each; the name says what is off or changed.
VARIANTS = {
    "base (the app's defaults)": {},
    "clip_fill off": {"clip_fill": False},
    "highlight_detail 0": {"highlight_detail": 0.0},
    "carry_chroma off": {"carry_chroma": False},
    "chroma_knee 1.0": {"chroma_knee": 1.0},
    "anchor off": {"anchor": False},
    "settle_grain off": {"settle_grain": False},
    "preserve_outside off": {"preserve_outside": False},
    "recovery highlights only": {"recovery_mode": "highlights"},
    "recovery shadows only": {"recovery_mode": "shadows"},
    "recovery off": {"recovery_mode": "off"},
    "lossy_source off": {"lossy_source": False},
    "source BT.1886 shoulder": {"source_curve": "bt1886_shoulder"},
    "clean_skies off": {"clean_skies": False},   # 1.5 Step 15: on by default, debands an 8-bit still
    "partial lift shared on": {"clip_fill_partial_lift_shared": True, "clip_fill_partial_lift_soft_stops": 0.0},   # row 24's rule as 5 Dec (all or nothing)
    "partial lift soft on": {"clip_fill_partial_lift_shared": True, "clip_fill_partial_lift_soft_stops": 0.05},   # row 24b (6 Dec)
}


def extract(movie: Path, frame: int, dst: Path) -> None:
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(movie), "-vf", f"select=eq(n\\,{frame})", "-vframes", "1",
                    "-pix_fmt", "rgb24", str(dst)], check=True)


def read_png(p: Path) -> np.ndarray:
    import cv2
    return cv2.imread(str(p), cv2.IMREAD_COLOR)[..., ::-1]


def read_exr(p: Path) -> np.ndarray:
    import OpenEXR
    with OpenEXR.File(str(p), separate_channels=True) as f:
        ch = f.channels()
        return np.stack([np.asarray(ch[c].pixels, np.float32) for c in "RGB"], -1)


def specks(src: np.ndarray, out: np.ndarray) -> np.ndarray:
    s = src.astype(np.int16)
    near = (np.minimum(s[..., 1], s[..., 2]) >= 253) & (s[..., 0] >= 240) & (s[..., 0] <= 253)
    r, g, b = out[..., 0], out[..., 1], out[..., 2]
    y = 0.2126 * r + 0.7152 * g + 0.0722 * b
    purple = (g < 0.97 * np.minimum(r, b)) & (y > 0.5)
    return near & purple


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--movie", default="D:\\video\\09V.mp4")
    ap.add_argument("--frames", default="1,30,60,90")
    ap.add_argument("--cli", default=str(REPO / "build" / "native_gate_b" / "cli" / "Release" / "rudra-native.exe"))
    ap.add_argument("--out", default=str(REPO / "bench" / "specks_09v"))
    ap.add_argument("--report", default="specks_09v_bisect", help="reports/<this>.md and .json (1.5: a run after a fix keeps the first)")
    ap.add_argument("--base-source", default="bt1886",
                    help="1.5 item 5: the base's Source (bt1886_shoulder: every variant on the default Source, the "
                         "'source' variant then switching to plain BT.1886). Use its own --out: renders are cached by variant")
    a = ap.parse_args(argv)
    if a.base_source != "bt1886":
        BASE["source_curve"] = a.base_source
        VARIANTS.pop("source BT.1886 shoulder", None)
        VARIANTS["source BT.1886 (plain)"] = {"source_curve": "bt1886"}
    # rudra-native in a test build has no DLLs beside it (0xC0000135, DLL not found): the PATH NATIVE_TESTS.ps1 gives
    # its tests: the build's tests\Release (OpenColorIO) and the OpenCV the build was configured with.
    import os
    import re
    build = Path(a.cli).resolve().parents[2]
    extra = [build / "tests" / "Release"]
    cache = build / "CMakeCache.txt"
    if cache.is_file():
        m = re.search(r"^OpenCV_DIR:\w+=(.*)$", cache.read_text(encoding="utf-8", errors="replace"), re.M)
        if m:
            extra.append(Path(m.group(1).strip()).parent / "bin")
    os.environ["PATH"] = os.pathsep.join(str(p) for p in extra if p.is_dir()) + os.pathsep + os.environ.get("PATH", "")
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    frames = [int(x) for x in a.frames.split(",") if x.strip()]
    table: dict[str, dict[int, int]] = {k: {} for k in VARIANTS}
    near_counts = {}
    for fr in frames:
        png = out / f"09V_{fr:04d}.png"
        if not png.exists():
            extract(Path(a.movie), fr, png)
        src = read_png(png)
        s = src.astype(np.int16)
        near_counts[fr] = int(((np.minimum(s[..., 1], s[..., 2]) >= 253) & (s[..., 0] >= 240) & (s[..., 0] <= 253)).sum())
        for i, (name, change) in enumerate(VARIANTS.items()):
            exr = out / f"09V_{fr:04d}_v{i:02d}.exr"
            if not exr.exists():
                params = {**BASE, **change}
                r = subprocess.run([a.cli, "master", "analytic", str(png), "--out", str(exr), "--params", json.dumps(params)],
                                   capture_output=True, text=True)
                if r.returncode != 0:
                    why = (r.stderr or r.stdout).strip()[:300] or ("a DLL it needs is not on the PATH"
                                                                    if r.returncode in (3221225781, -1073741515) else "")
                    print(f"frame {fr}, {name}: rudra-native failed ({r.returncode}): {why}")
                    if r.returncode in (3221225781, -1073741515):
                        sys.exit("stopped: rudra-native cannot start (DLL not found); pass --cli to a build that runs")
                    table[name][fr] = -1
                    continue
            m = specks(src, read_exr(exr))
            table[name][fr] = int(m.sum())
            if i == 0:   # the base's speck map: white where a speck is, over the source at a third
                import cv2
                vis = (src.astype(np.float32) / 3).astype(np.uint8)
                vis[m] = (255, 0, 255)
                cv2.imwrite(str(out / f"09V_{fr:04d}_specks.png"), vis[..., ::-1])
        print(f"frame {fr}: " + ", ".join(f"{k}={table[k][fr]}" for k in VARIANTS), flush=True)
    base = table["base (the app's defaults)"]
    L = ["# 09V residual specks: which stage makes them", "",
         f"Movie {a.movie}, frames {frames}; analytic master, Source {BASE['source_curve']}, linear Rec.709 float. A speck: source near white "
         "with red under the clip (min(G, B) >= 253, R 240-253), master purple (G under R and B by 3 %, above 0.5 x "
         "white). Candidates per frame: " + ", ".join(f"{f}: {n}" for f, n in near_counts.items()) + ".", "",
         "| variant | " + " | ".join(f"frame {f}" for f in frames) + " | total | vs base |", "|---|" + "---|" * (len(frames) + 2)]
    tb = sum(v for v in base.values() if v >= 0)
    for name, row in table.items():
        t = sum(v for v in row.values() if v >= 0)
        L.append(f"| {name} | " + " | ".join(str(row.get(f, "")) for f in frames) + f" | {t} | "
                 + ("—" if name.startswith("base") else (f"{(t - tb) / tb:+.0%}" if tb else "n/a")) + " |")
    L += ["", "A variant whose total falls to near 0 names the stage; several partial drops mean the specks need both."]
    (REPO / "reports" / f"{a.report}.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    (REPO / "reports" / f"{a.report}.json").write_text(json.dumps({"frames": frames, "candidates": near_counts,
                                                                        "counts": table, "base_params": BASE,
                                                                        "variants": VARIANTS}, indent=1), encoding="utf-8")
    print("\n".join(L))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
