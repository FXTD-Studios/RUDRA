#!/usr/bin/env python3
"""RUDRA 1.5 Step 21, checklist row 32: where the pipelined AI fill's time goes, on the ten check shots (6 Dec 2026).

For each movie in D:/video: the first FRAMES frames (two windows of 33 with an overlap of 8), the analytic master of
each through rudra-native (ACES 2065-1, BT.1886 source, as the app makes it), then AI fill v5 exactly as the app runs
it (native/app/genfill_job.cpp genfill_arguments, v4/v5 region re-render, 20 steps, pipelined), with
RUDRA_GENFILL_PROFILE=1 so the model's parts are timed apart (rudra/genfill/model.py): VAE encode, the transformer's
steps, VAE decode; and run.py's own parts (read, masks, model input, composite, fallback, settle, write, meters,
review). Wall time per frame too. Nothing is scored: this is a stopwatch, for the Step 21 decisions (8 Euler steps,
FP8 only if the transformer is the largest share).

    python tools/profile_genfill_1_5.py prepare --exe build/native_gate_b/cli/Release/rudra-native.exe
    python tools/profile_genfill_1_5.py fill
    python tools/profile_genfill_1_5.py report

Writes D:/rudra_step21_profile/<shot>/ (about 15-20 GB; G: is nearly full) (frames, master, fill) and reports/step21/profile.md and .json.
Resumable: a shot whose fill/genfill.json exists is not filled again.
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
OUT = REPO / "reports" / "step21"
WORK = Path(os.environ.get("RUDRA_STEP21_WORK", "D:/rudra_step21_profile"))
VIDEO = Path("D:/video")
SHOTS = ["01V", "02V", "03V", "04V", "07V", "09V", "Porch", "fire", "testwindow", "water"]
FRAMES = 58
BASE = Path("G:/datasets/models/Wan2.1-VACE-1.3B-diffusers")
LORA = Path("G:/rudra_training/research_genfill_v5_20261122/rudra_genfill.safetensors")


def movie(shot: str) -> Path:
    for ext in (".mp4", ".mov", ".mkv"):
        p = VIDEO / f"{shot}{ext}"
        if p.exists():
            return p
    raise SystemExit(f"no movie for {shot} in {VIDEO}")


def prepare(exe: str, frames: int) -> None:
    for shot in SHOTS:
        d = WORK / shot
        fr, ms = d / "frames", d / "master"
        fr.mkdir(parents=True, exist_ok=True)
        ms.mkdir(parents=True, exist_ok=True)
        if len(list(fr.glob("f.*.png"))) < frames:
            subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(movie(shot)), "-frames:v", str(frames),
                            "-start_number", "0", str(fr / "f.%06d.png")], check=True)
        params = json.dumps({"source_curve": "bt1886"})
        t0 = time.time()
        for i in range(frames):
            png, exr = fr / f"f.{i:06d}.png", ms / f"f.{i:06d}.exr"
            if exr.exists():
                continue
            r = subprocess.run([exe, "master", "analytic", str(png), "--out", str(exr), "--params", params],
                               capture_output=True, text=True)
            if r.returncode != 0 or not exr.exists():
                code = r.returncode & 0xFFFFFFFF
                raise SystemExit(f"rudra-native master failed on {png}: exit 0x{code:08X}\n{r.stderr[-600:]}\n{r.stdout[-300:]}")
        print(f"{shot}: {frames} frames and masters ready ({time.time() - t0:.0f} s)", flush=True)


def fill_args(shot: str, base: Path, lora: Path) -> list[str]:
    d = WORK / shot
    # native/app/genfill_job.cpp genfill_arguments, the v5 region re-render branch, BT.1886 condition, seed 0, 20 steps
    return ["-m", "rudra.genfill.run", "--master", str(d / "master"), "--out", str(d / "fill"),
            "--base", str(base), "--lora", str(lora),
            "--region-rerender", "--source", str(d / "frames"), "--condition", "bt1886",
            "--tau-high", "240", "--tau-low", "-1", "--feather", "8", "--brightness-model", "none",
            "--seed", "0", "--steps", "20",
            "--rerender-hue", "source", "--rerender-colour", "0.3", "--rerender-level", "3.3", "--rerender-smooth", "0.8",
            "--rerender-dip", "0.3", "--rerender-independent", "--rerender-calm", "0.9", "--rerender-full-last",
            "--rerender-hold-clipped", "thin", "--rerender-blend-still", "0.95", "--rerender-hold-calm", "0.95",
            "--json"]


def fill(base: Path, lora: Path) -> None:
    if not (base / "transformer" / "config.json").exists():
        raise SystemExit(f"no base model at {base}")
    if not lora.exists():
        raise SystemExit(f"no LoRA at {lora}")
    env = dict(os.environ, RUDRA_GENFILL_PROFILE="1", PYTHONPATH=str(REPO))
    for shot in SHOTS:
        d = WORK / shot
        if (d / "fill" / "genfill.json").exists():
            print(f"{shot}: filled already", flush=True)
            continue
        t0 = time.time()
        with open(d / "fill.log", "w", encoding="utf-8") as log:
            r = subprocess.run([sys.executable, *fill_args(shot, base, lora)], cwd=REPO, env=env, stdout=log,
                               stderr=subprocess.STDOUT)
        wall = time.time() - t0
        (d / "wall.json").write_text(json.dumps({"wall_s": wall, "exit": r.returncode}), encoding="utf-8")
        if r.returncode != 0:
            raise SystemExit(f"{shot}: the fill failed (exit {r.returncode}); see {d / 'fill.log'}")
        print(f"{shot}: filled in {wall / 60:.1f} min", flush=True)


def report() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    rows, tot = [], {}
    for shot in SHOTS:
        d = WORK / shot
        gj = d / "fill" / "genfill.json"
        if not gj.exists():
            continue
        g = json.loads(gj.read_text(encoding="utf-8"))
        st = g.get("stats", g)
        wall = json.loads((d / "wall.json").read_text())["wall_s"] if (d / "wall.json").exists() else st.get("seconds", 0)
        parts = dict(st.get("timing_seconds", {}))
        mp = st.get("model_parts_seconds", {})
        frames = int(st.get("frames", FRAMES)) or FRAMES
        row = {"shot": shot, "frames": frames, "wall_s": round(wall, 1), "run_s": st.get("seconds"),
               "windows": st.get("windows_generated"), "generated_fraction": st.get("generated_fraction"),
               "parts": parts, "model_parts": mp}
        rows.append(row)
        for k, v in list(parts.items()) + [("model." + k, v) for k, v in mp.items()]:
            tot[k] = tot.get(k, 0.0) + float(v)
        tot["wall"] = tot.get("wall", 0.0) + wall
        tot["frames"] = tot.get("frames", 0) + frames
    if not rows:
        raise SystemExit("nothing filled yet")
    (OUT / "profile.json").write_text(json.dumps({"rows": rows, "total": tot}, indent=1), encoding="utf-8")
    nf = max(tot["frames"], 1)
    model = tot.get("model", 0.0)
    mp = {k[6:]: v for k, v in tot.items() if k.startswith("model.")}
    lines = ["# Step 21: where AI fill's time goes (row 32)", "",
             f"AI fill v5 as the app runs it (20 steps, pipelined), the first {FRAMES} frames of each check shot, "
             "RUDRA_GENFILL_PROFILE=1 (the GPU synchronised around each model part, so the run is a little slower "
             "than a user's). Nothing scored.", "",
             f"**{len(rows)} shots, {int(tot['frames'])} frames, {tot['wall'] / 60:.1f} min: "
             f"{tot['wall'] / nf:.2f} s a frame.**", "", "## The model", "",
             "| Part | s | per frame | share of the model |", "| --- | ---: | ---: | ---: |"]
    for k in ("transformer", "vae_encode", "vae_decode"):
        v = mp.get(k, 0.0)
        lines.append(f"| {k} | {v:.0f} | {v / nf:.2f} | {100 * v / max(model, 1e-9):.0f} % |")
    rest = model - sum(mp.values())
    lines.append(f"| other (moves, scheduler, swap) | {rest:.0f} | {rest / nf:.2f} | {100 * rest / max(model, 1e-9):.0f} % |")
    lines += ["", "## The run's parts (seconds; composite, settle, meters, write and review run beside the GPU when "
              "pipelined, so they overlap the model)", "", "| Part | s | per frame | share of wall |", "| --- | ---: | ---: | ---: |"]
    for k in ("read", "codes_masks", "model_input", "model", "composite", "fallback", "settle", "write_exr", "meters", "review"):
        v = tot.get(k, 0.0)
        lines.append(f"| {k} | {v:.0f} | {v / nf:.2f} | {100 * v / max(tot['wall'], 1e-9):.0f} % |")
    lines += ["", "## Per shot", "", "| Shot | frames | windows | filled | wall min | s/frame | transformer s | VAE s |",
              "| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |"]
    for r in rows:
        m = r["model_parts"]
        gf = r["generated_fraction"]
        lines.append(f"| {r['shot']} | {r['frames']} | {r['windows']} | {100 * gf:.2f} % | {r['wall_s'] / 60:.1f} | "
                     f"{r['wall_s'] / max(r['frames'], 1):.2f} | {m.get('transformer', 0):.0f} | "
                     f"{m.get('vae_encode', 0) + m.get('vae_decode', 0):.0f} |" if gf is not None else
                     f"| {r['shot']} | {r['frames']} | {r['windows']} | - | {r['wall_s'] / 60:.1f} | - | - | - |")
    tr = mp.get("transformer", 0.0)
    largest = max(["transformer", "vae", "the rest"], key=lambda k: {"transformer": tr,
                  "vae": mp.get("vae_encode", 0) + mp.get("vae_decode", 0), "the rest": tot["wall"] - model}[k])
    lines += ["", f"## For the Step 21 decisions", "",
              f"- Largest share: **{largest}** (transformer {100 * tr / max(tot['wall'], 1e-9):.0f} % of wall).",
              "- Fast v5 mode (8 Euler steps) cuts the transformer's steps from 20 to 8: about "
              f"{tr * (1 - 8 / 20) / nf:.2f} s a frame saved at most.",
              "- FP8 is worth registering only if the transformer is the largest share (the plan's rule)."]
    (OUT / "profile.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("\n".join(lines))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("part", choices=("prepare", "fill", "report"))
    ap.add_argument("--exe", default=str(REPO / "build" / "native_gate_b" / "cli" / "Release" / "rudra-native.exe"))
    ap.add_argument("--frames", type=int, default=FRAMES)
    ap.add_argument("--base", default=str(BASE))
    ap.add_argument("--lora", default=str(LORA))
    a = ap.parse_args(argv)
    if a.part == "prepare":
        prepare(a.exe, a.frames)
    elif a.part == "fill":
        fill(Path(a.base), Path(a.lora))
    else:
        report()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
