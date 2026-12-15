"""G13: a single-render speed baseline for the analytic route, one render at a time, per resolution.

    .venv\\Scripts\\python.exe tools\\g13\\speed_baseline.py --manifest G:\\datasets\\corpora\\rudra_1_5_mix2\\moves\\video_manifest_split.jsonl \
        --out G:\\datasets\\g13_speed

Source: the first mix2 val clip (development data; no BM1 test clip), its 9 frames played forward and back until there
are --frames frames, scaled to each size. Speed only: the picture is not judged here.
For each size (HD 1920x1080, UHD 3840x2160, 4K DCI 4096x2160) and output (lossless ffv1rgb16 master; HDR10 at HD only,
to show what the encode adds), --runs renders in a row, each a fresh CLI process. Run 1 is reported as "first" (cold
for this size: decode, file cache, allocations); later runs as "repeat" (warm). Recorded per run: wall time, the CLI's
own elapsed_seconds, frames, seconds per frame, and peak memory of the CLI process when psutil is installed.
B0's 2.05 s/frame was with 6 renders side by side; this is one render alone, so the two are different measures.
"""
from __future__ import annotations

import argparse
import json
import os
import platform
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(REPO), str(REPO / "tools" / "b0")]
import run as b0  # noqa: E402

SIZES = {"HD": (1920, 1080), "UHD": (3840, 2160), "DCI4K": (4096, 2160)}


def plan(sizes=SIZES) -> list[tuple[str, str]]:
    """(size, format) pairs: the master at every size, HDR10 at HD only."""
    return [(s, "ffv1rgb16") for s in sizes] + [("HD", "hdr10")]


def pingpong(frames: list[str], n: int) -> list[str]:
    """frames forward then back (no repeated end frames) until n frames."""
    cycle = frames + frames[-2:0:-1] if len(frames) > 1 else list(frames)
    return [cycle[i % len(cycle)] for i in range(n)]


def summarise(rows: list[dict]) -> dict:
    out = {}
    for r in rows:
        key = f"{r['size']} {r['format']}"
        d = out.setdefault(key, {"first_s_per_frame": None, "repeat_s_per_frame": [], "peak_rss_gb": None})
        if r["run"] == 1:
            d["first_s_per_frame"] = r["s_per_frame"]
        else:
            d["repeat_s_per_frame"].append(r["s_per_frame"])
        if r.get("peak_rss_gb") is not None:
            d["peak_rss_gb"] = max(d["peak_rss_gb"] or 0.0, r["peak_rss_gb"])
    for d in out.values():
        rep = sorted(d["repeat_s_per_frame"])
        d["repeat_median_s_per_frame"] = rep[len(rep) // 2] if rep else None
    return out


def machine() -> dict:
    info = {"system": platform.system(), "release": platform.release(), "processor": platform.processor(),
            "logical_cpus": os.cpu_count()}
    try:
        import psutil
        info["ram_gb"] = round(psutil.virtual_memory().total / 2**30, 1)
    except ImportError:
        info["ram_gb"] = None
    return info


def make_source(a, frames: list[str], size: str) -> Path:
    w, h = SIZES[size]
    src = a.out / f"src_{size}_{a.frames}.mkv"
    if src.exists():
        return src
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False, encoding="utf-8") as f:
        for p in pingpong(frames, a.frames):
            f.write(f"file '{Path(p).as_posix()}'\nduration {1 / b0.FPS:.6f}\n")
        lst = f.name
    part = src.with_suffix(".part.mkv")
    b0.run(["ffmpeg", "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", lst, "-r", str(b0.FPS),
            "-vf", f"scale={w}:{h}:flags=bicubic,scale=out_color_matrix=bt709:out_range=tv", "-c:v", "ffv1",
            "-pix_fmt", "yuv420p", "-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709",
            "-color_range", "tv", str(part)])
    Path(lst).unlink()
    part.replace(src)
    return src


def timed_render(a, src: Path, fmt: str, out: Path) -> dict:
    cmd = [str(a.cli), "video", "-", str(src), "--output", str(out), "--format", fmt, "--grade", str(b0.GRADE),
           "--input-transfer", "rec709", "--input-primaries", "rec709", "--dynamic-metadata", "off"]
    peak = {"rss": None}
    t0 = time.perf_counter()
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=b0.cli_env())
    try:
        import psutil
        proc = psutil.Process(p.pid)

        def watch():
            while p.poll() is None:
                try:
                    peak["rss"] = max(peak["rss"] or 0, proc.memory_info().rss)
                except Exception:
                    pass
                time.sleep(0.1)
        th = threading.Thread(target=watch, daemon=True)
        th.start()
    except ImportError:
        th = None
    _, err = p.communicate()
    wall = time.perf_counter() - t0
    if th:
        th.join(timeout=1)
    if p.returncode != 0:
        raise RuntimeError(f"rudra-native failed ({p.returncode}): {err.decode(errors='replace')[-600:]}")
    rep = out.with_name(out.name + ".json")
    elapsed = json.loads(rep.read_text(encoding="utf-8")).get("elapsed_seconds") if rep.exists() else None
    return {"wall_s": round(wall, 3), "cli_elapsed_s": elapsed,
            "peak_rss_gb": round(peak["rss"] / 2**30, 2) if peak["rss"] else None}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--manifest", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--frames", type=int, default=24)
    ap.add_argument("--runs", type=int, default=2)
    ap.add_argument("--cli", type=Path, default=b0.CLI)
    a = ap.parse_args(argv)
    a.out.mkdir(parents=True, exist_ok=True)
    clip = next(json.loads(l) for l in a.manifest.read_text(encoding="utf-8").splitlines()
                if l.strip() and json.loads(l).get("split") == "val")
    log = a.out / "speed.jsonl"
    rows = []
    for size, fmt in plan():
        src = make_source(a, clip["sdr_frames"], size)
        for run_no in range(1, a.runs + 1):
            out = a.out / f"out_{size}_{fmt}_{run_no}.{'mov' if fmt == 'hdr10' else 'mkv'}"
            for old in (out, out.with_name(out.name + ".json")):
                if old.exists():
                    old.unlink()
            t = timed_render(a, src, fmt, out)
            frames = a.frames
            row = {"size": size, "width_height": list(SIZES[size]), "format": fmt, "run": run_no, "frames": frames,
                   **t, "s_per_frame": round((t["cli_elapsed_s"] or t["wall_s"]) / frames, 4),
                   "basis": "cli_elapsed" if t["cli_elapsed_s"] else "wall"}
            rows.append(row)
            with open(log, "a", encoding="utf-8") as f:
                f.write(json.dumps(row) + "\n")
            print(f"{size:6s} {fmt:10s} run {run_no}: {row['s_per_frame']:.3f} s/frame "
                  f"(wall {t['wall_s']:.1f} s, peak {t['peak_rss_gb']} GB)", flush=True)
    summary = {"what": "G13 single-render speed baseline (analytic route, defaults of configs/b0_grade_1_5.json)",
               "clip": clip["clip_id"], "frames": a.frames, "runs": a.runs, "machine": machine(),
               "cli": str(a.cli), "results": summarise(rows)}
    (a.out / "speed_summary.json").write_text(json.dumps(summary, indent=1) + "\n", encoding="utf-8")
    print(json.dumps(summary, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
