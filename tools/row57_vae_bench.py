"""RUDRA 1.5 checklist row 57 (8 Dec 2026): AI fill v5 at the 16 GB card's limit, and where the VAE's time goes.

    .venv\\Scripts\\python.exe tools\\row57_vae_bench.py prepare      # 33 frames of 09V from the Step 21 profile's work
    .venv\\Scripts\\python.exe tools\\row57_vae_bench.py run          # each variant, one at a time (GPU, about 30 min)
    .venv\\Scripts\\python.exe tools\\row57_vae_bench.py report       # reports\\row57\\vae_bench.md and .json

One window (33 frames) of D:\\video\\09V.mp4, filled with AI fill v5 exactly as the app runs it
(tools/profile_genfill_1_5.py fill_args: the region fill, 20 steps, seed 0), with the model's parts timed
(RUDRA_GENFILL_PROFILE=1), in five variants, each in a process of its own:
  shipped        --low-memory off: what a 16 GB card runs today
  swap           --low-memory swap: the transformer leaves the GPU while the VAE works
  cudnn          shipped + RUDRA_GENFILL_CUDNN_BENCHMARK=1 (torch.backends.cudnn.benchmark)
  channels_last  shipped + RUDRA_GENFILL_VAE_CHANNELS_LAST=1 (the VAE and its tensors in channels-last-3d)
  fp16           shipped + RUDRA_GENFILL_VAE_DTYPE=fp16 (the VAE in half precision; row 34's question)
For each: the wall time, the VAE's decode and encode and the transformer's seconds, the peak GPU memory (reserved and
allocated, torch's counters), and how far its picture is from the shipped one (every filled EXR, R G B: the largest
difference, in stops where the shipped value is above 1e-4, and the share of pixels that differ). Measured, not gated:
a change that follows (swap on 16 GB cards if identical and no slower) is decided from it.
Resumable: a variant whose fill is complete is not run again. Run it with the GPU idle: nothing else on it.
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
import profile_genfill_1_5 as pg  # noqa: E402

SRC = Path("D:/rudra_step21_profile/09V")
WORK = Path(os.environ.get("RUDRA_ROW57_WORK", "D:/rudra_row57"))
OUT = REPO / "reports" / "row57"
FRAMES = 33
VARIANTS = {
    "shipped": ("off", {}),
    "swap": ("swap", {}),
    "cudnn": ("off", {"RUDRA_GENFILL_CUDNN_BENCHMARK": "1"}),
    "channels_last": ("off", {"RUDRA_GENFILL_VAE_CHANNELS_LAST": "1"}),
    "fp16": ("off", {"RUDRA_GENFILL_VAE_DTYPE": "fp16"}),
}


def prepare() -> None:
    for sub, pat in (("frames", "f.{:06d}.png"), ("master", "f.{:06d}.exr"), ("master", "f.{:06d}.json")):
        d = WORK / "clip" / sub
        d.mkdir(parents=True, exist_ok=True)
        for i in range(FRAMES):
            s, t = SRC / sub / pat.format(i), d / pat.format(i)
            if not s.exists() and pat.endswith(".json"):
                continue   # a master's sidecar, when it has one
            if not s.exists():
                raise SystemExit(f"no {s}: run tmp\\STEP21_PROFILE_1_5.ps1's prepare first")
            if not t.exists():
                shutil.copy2(s, t)
    print(f"{FRAMES} frames and masters of 09V in {WORK / 'clip'}")


def fill_args(out: Path, base: Path, lora: Path, mode: str) -> list[str]:
    a = pg.fill_args("09V", base, lora)
    clip = WORK / "clip"
    a[a.index("--master") + 1] = str(clip / "master")
    a[a.index("--out") + 1] = str(out)
    a[a.index("--source") + 1] = str(clip / "frames")
    return a + ["--low-memory", mode]


def gpu_now() -> str:
    try:
        r = subprocess.run(["nvidia-smi", "--query-gpu=name,utilization.gpu,memory.used,memory.total",
                            "--format=csv,noheader"], capture_output=True, text=True, timeout=20)
        return r.stdout.strip()
    except Exception as e:  # noqa: BLE001
        return f"nvidia-smi: {e}"


def run(base: Path, lora: Path) -> None:
    if not (base / "transformer" / "config.json").exists():
        raise SystemExit(f"no base model at {base}")
    if not lora.exists():
        raise SystemExit(f"no LoRA at {lora}")
    for name, (mode, extra) in VARIANTS.items():
        d = WORK / name
        gj = d / "fill" / "genfill.json"
        if gj.exists() and json.loads(gj.read_text(encoding="utf-8")).get("stats", {}).get("complete"):
            print(f"{name}: done already", flush=True)
            continue
        if (d / "fill").exists():
            shutil.rmtree(d / "fill")
        d.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, RUDRA_GENFILL_PROFILE="1", PYTHONPATH=str(REPO), **extra)
        before = gpu_now()
        t0 = time.time()
        with open(d / "fill.log", "w", encoding="utf-8") as log:
            r = subprocess.run([sys.executable, *fill_args(d / "fill", base, lora, mode)], cwd=REPO, env=env,
                               stdout=log, stderr=subprocess.STDOUT)
        wall = time.time() - t0
        done = {}
        for line in (d / "fill.log").read_text(encoding="utf-8", errors="replace").splitlines():
            try:
                o = json.loads(line)
            except ValueError:
                continue
            if isinstance(o, dict) and o.get("event") == "done":
                done = o
        (d / "run.json").write_text(json.dumps({"wall_s": round(wall, 1), "exit": r.returncode, "gpu_before": before,
                                                "memory": done.get("memory", {}), "env": extra, "mode": mode}, indent=1),
                                    encoding="utf-8")
        print(f"{name}: exit {r.returncode}, {wall / 60:.1f} min, memory {done.get('memory', {})}", flush=True)


def read_rgb(p: Path) -> np.ndarray:
    import OpenEXR
    ch = OpenEXR.File(str(p)).channels()
    if "RGB" in ch:
        return np.asarray(ch["RGB"].pixels, np.float32)
    return np.stack([np.asarray(ch[c].pixels, np.float32) for c in ("R", "G", "B")], axis=-1)


def compare(a_dir: Path, b_dir: Path) -> dict:
    names = sorted(p.name for p in a_dir.glob("*.exr"))
    worst_stops, differ, total = 0.0, 0, 0
    for n in names:
        b = b_dir / n
        if not b.exists():
            return {"frames": len(names), "missing": n}
        x, y = read_rgb(a_dir / n), read_rgb(b)
        d = np.abs(x - y).max(axis=-1)
        differ += int((d > 0).sum())
        total += d.size
        m = x > 1e-4
        if m.any():
            s = np.abs(np.log2(np.maximum(y[m], 1e-9) / x[m]))
            worst_stops = max(worst_stops, float(s.max()))
    return {"frames": len(names), "identical": differ == 0, "pixels_differing": round(differ / max(total, 1), 6),
            "largest_stops": round(worst_stops, 4)}


def report() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    rows = {}
    for name in VARIANTS:
        d = WORK / name
        gj, rj = d / "fill" / "genfill.json", d / "run.json"
        if not gj.exists() or not rj.exists():
            continue
        g, r = json.loads(gj.read_text(encoding="utf-8")), json.loads(rj.read_text(encoding="utf-8"))
        st = g.get("stats", {})
        rows[name] = {"wall_s": r["wall_s"], "exit": r["exit"], "complete": st.get("complete"),
                      "model_parts_s": st.get("model_parts_seconds", {}), "memory": r.get("memory", {}),
                      "gpu_before": r.get("gpu_before"), "identity": g.get("model", {})}
    if "shipped" not in rows:
        raise SystemExit("the shipped variant has not run")
    for name in rows:
        rows[name]["vs_shipped"] = ({"identical": True} if name == "shipped" else
                                    compare(WORK / "shipped" / "fill", WORK / name / "fill"))
    (OUT / "vae_bench.json").write_text(json.dumps(rows, indent=1), encoding="utf-8")
    L = ["# Row 57: AI fill v5 at the 16 GB card's limit, where the VAE's time goes", "",
         f"One window ({FRAMES} frames) of 09V, AI fill v5 as the app runs it, the model's parts timed "
         "(RUDRA_GENFILL_PROFILE=1, so a little slower than a user's run). Peak memory: torch's counters. "
         "Against shipped: every filled EXR, R G B.", "",
         "| variant | wall s | VAE decode s | VAE encode s | transformer s | peak reserved GB | peak allocated GB | "
         "against shipped |", "|---|---|---|---|---|---|---|---|"]
    for name, r in rows.items():
        mp, mem, v = r["model_parts_s"], r["memory"], r["vs_shipped"]
        vs = ("same picture" if v.get("identical") else
              f"{v.get('pixels_differing', 0):.2%} of pixels differ, largest {v.get('largest_stops', 0)} stop"
              if "missing" not in v else f"missing {v['missing']}")
        ok = "" if r["complete"] and r["exit"] == 0 else " (did not finish)"
        L.append(f"| {name}{ok} | {r['wall_s']} | {mp.get('vae_decode', '-')} | {mp.get('vae_encode', '-')} | "
                 f"{mp.get('transformer', '-')} | {mem.get('peak_reserved_gb', '-')} | {mem.get('peak_allocated_gb', '-')} | "
                 f"{vs} |")
    L += ["", "GPU before each run: " + "; ".join(f"{k}: {r['gpu_before']}" for k, r in rows.items())]
    (OUT / "vae_bench.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("part", choices=("prepare", "run", "report"))
    ap.add_argument("--base", default=str(pg.BASE))
    ap.add_argument("--lora", default=str(pg.LORA))
    a = ap.parse_args(argv)
    {"prepare": prepare, "run": lambda: run(Path(a.base), Path(a.lora)), "report": report}[a.part]()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
