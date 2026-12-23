#!/usr/bin/env python3
"""1.5 Step 10, gate part (2): flicker on the ten check shots (every movie in D:\\video), measured on the rendered
output as the shot check's gate T does (rudra/genfill/run.py FlickerMeter): over pixels the SDR clips (max code
>= 250) and holds still (no channel moves more than 2 codes since the frame before), the frame-to-frame change of the
picture's log2 luminance; its 95th percentile must be under 0.10 stop on every shot.

    python tools/step10_flicker.py --checkpoint runs/step10_v1/best.pt [--video D:\\video] [--device cuda]
    python tools/step10_flicker.py --analytic-only            # the 1.5 default's own flicker, for reference

Frames are decoded by ffmpeg to 8-bit RGB at --width (960 by default) and rebuilt in order, each from its window of
frames (mirrored at the shot's ends). Writes reports/<name>.json and .md.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import subprocess
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
from training.step10_common import WINDOW  # noqa: E402

CLIP_CODE, STILL_CODES, LIMIT = 250, 2, 0.10
BINS = np.linspace(0.0, 4.0, 4001)
W2020 = np.array([0.2627, 0.6780, 0.0593], np.float32)


class Meter:
    def __init__(self):
        self.hist = np.zeros(len(BINS) - 1, np.int64)
        self.prev = None

    def add(self, codes8: np.ndarray, rgb: np.ndarray) -> None:
        y = rgb.astype(np.float32) @ W2020
        if self.prev is not None:
            pc, py = self.prev
            still = ((codes8.max(-1) >= CLIP_CODE) & (np.abs(codes8.astype(np.int16) - pc.astype(np.int16)).max(-1) <= STILL_CODES)
                     & (y > 0) & (py > 0))
            if still.any():
                d = np.abs(np.log2(y[still]) - np.log2(py[still]))
                self.hist += np.histogram(np.minimum(d, BINS[-1] - 1e-6), BINS)[0]
        self.prev = (codes8, y)

    def p95(self):
        n = int(self.hist.sum())
        if n == 0:
            return None, 0
        k = int(np.searchsorted(np.cumsum(self.hist), 0.95 * n))
        return float(BINS[min(k + 1, len(BINS) - 1)]), n


def frames(movie: Path, width: int):
    probe = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height",
                            "-of", "json", str(movie)], capture_output=True, text=True, check=True)
    s = json.loads(probe.stdout)["streams"][0]
    h = int(round(s["height"] * width / s["width"] / 2) * 2)
    p = subprocess.Popen(["ffmpeg", "-v", "error", "-i", str(movie), "-vf", f"scale={width}:{h}:flags=area",
                          "-pix_fmt", "rgb24", "-f", "rawvideo", "-"], stdout=subprocess.PIPE)
    n = width * h * 3
    while True:
        b = p.stdout.read(n)
        if len(b) < n:
            break
        yield np.frombuffer(b, np.uint8).reshape(h, width, 3)
    p.wait()


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--checkpoint")
    ap.add_argument("--analytic-only", action="store_true")
    ap.add_argument("--width", type=int, default=960)
    ap.add_argument("--device", default="cuda")
    ap.add_argument("--name", default=None)
    ap.add_argument("--freeze", action="store_true",
                    help="before training: write the check shots' names and SHA-256 into the Step 10 registration (once)")
    a = ap.parse_args(argv)
    reg_path = REPO / "configs" / "experiments" / "step10_time_aware_residual_1_5.json"
    reg = json.loads(reg_path.read_text(encoding="utf-8"))
    frozen = reg.get("baselines_measured", {}).get("check_shots")
    shots_now = sorted(p for p in Path(a.video).iterdir() if p.suffix.lower() in (".mov", ".mp4", ".mxf"))
    if a.freeze:   # 1.5: the registration's promise ("the baseline run writes their names and SHA-256 here")
        rows = [{"shot": p.name, "sha256": hashlib.sha256(p.read_bytes()).hexdigest(), "bytes": p.stat().st_size}
                for p in shots_now]
        if frozen and frozen.get("shots") != rows:
            sys.exit("the check shots are already frozen in the registration and differ from what is in "
                     f"{a.video} now: stop and look into it before going on")
        if not frozen:
            import datetime
            reg.setdefault("baselines_measured", {})["check_shots"] = {
                "frozen": datetime.date.today().isoformat(), "folder": a.video, "shots": rows}
            reg_path.write_text(json.dumps(reg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        print(f"{len(rows)} check shots frozen in {reg_path.name}: " + ", ".join(r["shot"] for r in rows))
        return 0
    if frozen:   # a gate run measures the frozen shots, unchanged
        want = {r["shot"]: r["sha256"] for r in frozen["shots"]}
        if set(want) != {p.name for p in shots_now}:   # as sets: Windows sorts paths without case ("fire" < "Porch")
            sys.exit(f"{a.video} does not hold the frozen check shots: {sorted(want)}")
    if not shutil.which("ffmpeg"):
        sys.exit("ffmpeg is not on the PATH")
    if not a.checkpoint and not a.analytic_only:
        sys.exit("--checkpoint or --analytic-only")
    import torch
    from training.step10_common import window_of
    from training.step10_model import Step10Net, analytic_shoulder
    net = None
    if a.checkpoint:
        ck = torch.load(a.checkpoint, map_location=a.device, weights_only=True)
        net = Step10Net(width=ck["config"]["width"]).to(a.device).eval()
        net.load_state_dict(ck["model"])
    movies = sorted(p for p in Path(a.video).iterdir() if p.suffix.lower() in (".mov", ".mp4", ".mxf"))
    rows = []
    for mv in movies:
        sha = hashlib.sha256(mv.read_bytes()).hexdigest()
        if frozen and {r["shot"]: r["sha256"] for r in frozen["shots"]}.get(mv.name) != sha:
            sys.exit(f"{mv.name} is not the frozen check shot (SHA-256 changed): stop and look into it before going on")
        meters = {"analytic_shoulder": Meter(), **({"step10": Meter()} if net else {})}
        allf = list(frames(mv, a.width))   # the shots are short (seconds); kept whole for the mirrored ends
        for i, f in enumerate(allf):
            codes = torch.from_numpy(f.astype(np.float32) / 255.0).permute(2, 0, 1)[None].to(a.device)
            with torch.no_grad():
                meters["analytic_shoulder"].add(f, analytic_shoulder(codes)[0].permute(1, 2, 0).cpu().numpy())
                if net is not None:
                    win = window_of(allf, i, WINDOW)
                    x = torch.from_numpy(np.stack(win).astype(np.float32) / 255.0).permute(0, 3, 1, 2)[None].to(a.device)
                    h, w = x.shape[-2:]
                    x = torch.nn.functional.pad(x.flatten(0, 1), (0, (-w) % 8, 0, (-h) % 8), mode="replicate").unflatten(0, (1, WINDOW))
                    hdr = net.hdr(x)[0, :, :h, :w].permute(1, 2, 0).float().cpu().numpy()
                    meters["step10"].add(f, hdr)
        row = {"shot": mv.name, "sha256": sha, "frames": len(allf)}
        for k, m in meters.items():
            p, n = m.p95()
            row[k] = {"t_p95_stops": p, "pixels": n, "pass": None if p is None else p < LIMIT}
        rows.append(row)
        print(json.dumps(row), flush=True)
    name = a.name or ("step10_flicker_" + (Path(a.checkpoint).parent.name if a.checkpoint else "analytic"))
    out = {"limit_stops": LIMIT, "video": a.video, "width": a.width, "checkpoint": a.checkpoint, "shots": rows,
           "step10_pass_all": all(r.get("step10", {}).get("pass") is not False for r in rows) if net else None}
    (REPO / "reports" / f"{name}.json").write_text(json.dumps(out, indent=1), encoding="utf-8")
    L = [f"# Step 10 flicker on the check shots ({name})", "", f"Limit: T p95 under {LIMIT} stop on every shot.", "",
         "| shot | frames | 1.5 default T p95 | Step 10 T p95 |", "|---|---|---|---|"]
    f = lambda d: "—" if not d or d["t_p95_stops"] is None else f"{d['t_p95_stops']:.3f}" + ("" if d["pass"] else " FAIL")
    L += [f"| {r['shot']} | {r['frames']} | {f(r['analytic_shoulder'])} | {f(r.get('step10'))} |" for r in rows]
    (REPO / "reports" / f"{name}.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
