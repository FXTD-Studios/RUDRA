"""Registered 1.5 development-only native single-frame screen. No test-set argument."""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import sys
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT), str(ROOT / "tools")]
from tools.b0 import run as b0
from pipeline import sdr_paths
import step20_realsdr as real

REG = ROOT / "configs/experiments/h0_h1b_dev_screen_1_5.json"
DEFAULT = "bt1886_shoulder"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def dump(path, data):
    with path.open("x", encoding="utf8") as f:
        json.dump(data, f, indent=2, allow_nan=False)


def selected(reg):
    path = ROOT / reg["manifest"]
    if digest(path) != reg["manifest_sha256"] or digest(b0.CLI) != reg["cli_sha256"]:
        raise ValueError("Development manifest or CLI does not match registration")
    shots = defaultdict(list)
    for it in json.loads(path.read_text())["items"]:
        shots[it["title"], it["shot"]].append(it)
    if len(shots) != 24:
        raise ValueError("Incomplete development set")
    return [items[len(items)//2] for items in shots.values()]


def byte(x):
    return np.rint(np.clip(x, 0, 1) * 255).astype(np.uint8)


def sources(it):
    codes, nits = real.read(it)
    h, w = codes.shape[:2]
    size = (320, 2 * round(160 * h / w))
    target = cv2.resize(nits, size, interpolation=cv2.INTER_AREA)
    linear = np.maximum(target @ real.M2020_709.T, 0) * (4 / 203)
    for look in ("aces1", "agx", "camera_log"):
        c = sdr_paths.render_codes(linear, dict(path=look, render_ev=0, oetf="bt1886"))
        display = c ** 2.4
        raw = byte(sdr_paths._encode(display, "srgb"))
        v = raw.astype(np.float64) / 255
        restored = np.where(v <= .04045, v / 12.92, ((v + .055) / 1.055) ** 2.4)
        yield look, linear @ real.s10.M709_2020.T * 203, {
            "canonical": byte(c), "srgb_raw": raw, "srgb_normalized": byte(restored ** (1 / 2.4))}
    yield "real_trim", target, {"canonical": byte(cv2.resize(codes, size, interpolation=cv2.INTER_AREA))}


def ffmpeg(args, data=None):
    return subprocess.run(["ffmpeg", "-v", "error", *args], input=data, env=b0.cli_env(),
                          stdout=subprocess.PIPE, check=True).stdout


def prepare(out, reg):
    items = selected(reg)
    out.mkdir(parents=True, exist_ok=False)
    records = [{"asset": it["asset_id"], "hdr": digest(Path(it["hdr_path"])),
                "sdr": digest(Path(it["sdr_path"]))} for it in items]
    dump(out / "inputs.json", {"registration": digest(REG), "inputs": records})
    for curve in reg["curves"]:
        dump(out / (curve + ".json"), {"analytic": True, "source_curve": curve})
    tasks = []
    for i, it in enumerate(items):
        for look, truth, arms in sources(it):
            d = out / f"{i:02d}_{look}"
            d.mkdir()
            np.save(d / "truth.npy", truth)
            for arm, codes in arms.items():
                np.save(d / f"{arm}.npy", codes)
                h, w = codes.shape[:2]
                movie = d / (arm + ".mkv")
                ffmpeg(["-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{w}x{h}", "-r", "24",
                        "-i", "-", "-vf", "scale=out_color_matrix=bt709:out_range=tv", "-c:v", "ffv1",
                        "-pix_fmt", "yuv420p", "-color_primaries", "bt709", "-color_trc", "bt709",
                        "-colorspace", "bt709", "-color_range", "tv", str(movie)], codes.tobytes())
                curves = reg["curves"] if arm == "canonical" else [DEFAULT]
                tasks.extend((d.name, arm, c) for c in curves)
    dump(out / "tasks.json", tasks)


def render(out, task):
    name, arm, curve = task
    movie = out / name / f"{arm}_{curve}.mkv"
    if movie.exists():
        return
    part = movie.with_suffix(".part.mkv")
    cli = out / "runtime" / b0.CLI.name
    if not cli.exists():
        cli = b0.CLI
    b0.run([str(cli), "video", "-", str(out / name / (arm + ".mkv")), "--output", str(part),
            "--format", "ffv1rgb16", "--grade", str(out / (curve + ".json")),
            "--input-transfer", "rec709", "--input-primaries", "rec709", "--dynamic-metadata", "off"])
    part.rename(movie)


def decode(movie, shape):
    rgb = ffmpeg(["-i", str(movie), "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"])
    return b0.pq_to_nits(np.frombuffer(rgb, "<u2").reshape(shape).astype(np.float64) / 65535)


def check_run(out, reg):
    selected(reg)
    cli = out / "runtime" / b0.CLI.name
    if cli.exists() and digest(cli) != reg["cli_sha256"]:
        raise ValueError("Runtime copy does not match the registered CLI")
    if json.loads((out / "inputs.json").read_text())["registration"] != digest(REG):
        raise ValueError("Changed registration")
    tasks = json.loads((out / "tasks.json").read_text())
    expected = {(f"{i:02d}_{look}", arm, curve) for i in range(24) for look in reg["looks"]
                for arm in (["canonical"] if look == "real_trim" else ["canonical", "srgb_raw", "srgb_normalized"])
                for curve in (reg["curves"] if arm == "canonical" else [DEFAULT])}
    if len(tasks) != len(expected) or set(map(tuple, tasks)) != expected:
        raise ValueError("Invalid task manifest")
    return tasks


def main():
    if sys.platform == "win32":
        import ctypes
        ctypes.windll.kernel32.SetErrorMode(0x8003)  # surface missing DLLs without blocking on a dialog
    p = argparse.ArgumentParser()
    p.add_argument("cmd", choices=["render", "measure"])
    p.add_argument("out", type=Path)
    p.add_argument("--jobs", type=int, default=3)
    args = p.parse_args()
    out = args.out.resolve()
    reg = json.loads(REG.read_text())
    if args.cmd == "render" and not out.exists():
        prepare(out, reg)
    tasks = check_run(out, reg)
    if args.cmd == "render":
        render(out, tasks[0])
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            for i, _ in enumerate(pool.map(lambda t: render(out, t), tasks[1:]), 2):
                if i % 100 == 0:
                    print(i, "/", len(tasks), flush=True)
        print("Complete", len(tasks))
    else:
        from tools.h0.compare import measure
        measure(out, reg, tasks)


if __name__ == "__main__":
    main()
