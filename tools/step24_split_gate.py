#!/usr/bin/env python3
"""1.5 Step 24, the manual-region split's gate (configs/experiments/step24_reflection_detector_1_5.json,
amendment_2026_12_06_manual_region_gate): parts (3), (4) and (6), through the shipped command line.

    python tools/step24_split_gate.py composites --exe build/native_gate_b/cli/Release/rudra-native.exe [--workers 6]
    python tools/step24_split_gate.py flicker    --exe ... [--video D:\\video] [--workers 6]
    python tools/step24_split_gate.py report      # reports/step24/split_gate.md and .json from the two parts

Part (3): each test composite with a pane, every frame: the master (Reflection 1) and Base (Reflection 0) inside a
rectangle window on the pane's bounding box, against the known base, inside the visible reflection.
Part (4): the ten check shots, every frame at 960 wide, Reflection 0.5 in a centred ellipse vs the master: T p95.
Part (6): seconds per frame of the split at each check shot's own size. Nothing here is tuned: one run, as registered.
"""
from __future__ import annotations

import os

os.environ.setdefault("OPENCV_IO_ENABLE_OPENEXR", "1")   # before cv2 is imported anywhere

import argparse
import json
import shutil
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO))
import cv2  # noqa: E402
import step24_glass_composites as gc  # noqa: E402
from step10_flicker import Meter, frames as movie_frames  # noqa: E402

COMPOSITES = Path(r"G:\datasets\corpora\rudra_reflection_composites_1_5")
OUT = REPO / "reports" / "step24"
SEED, DRAWS = 20261206, 10000
Y709 = np.array([0.2126, 0.7152, 0.0722], np.float32)
FEATHER = 0.03


def params(window: dict, amount: float) -> str:
    return json.dumps({"source_curve": "bt1886", "container": "rec709", "exr_half": False,
                       "reflection": {"window": {**window, "feather": FEATHER}, "amount": amount, "view": "picture",
                                      "source_bits": 8}})


def run_master(exe: str, image: Path, out: Path, window: dict, amount: float) -> float:
    t0 = time.perf_counter()
    r = subprocess.run([exe, "master", "analytic", str(image), "--out", str(out), "--params", params(window, amount)],
                       capture_output=True, text=True)
    dt = time.perf_counter() - t0
    if r.returncode != 0 or not out.exists():
        code = r.returncode & 0xFFFFFFFF
        hint = " (0xC0000135: a DLL it needs was not found)" if code == 0xC0000135 else ""
        raise SystemExit(f"rudra-native master failed on {image}: exit {r.returncode} (0x{code:08X}){hint}; "
                         f"out exists: {out.exists()}\nstderr: {r.stderr.strip()[-600:]}\nstdout: {r.stdout.strip()[-600:]}")
    return dt


def read_exr(p: Path) -> np.ndarray:
    # 6 Dec: the OpenEXR module first, as tools/bisect_09v_specks.py reads rudra-native's masters (the venv's OpenCV
    # returned None on them on Windows); OpenCV only if the module is missing. Channels R, G, B in any layer naming.
    try:
        import OpenEXR
    except ImportError:
        OpenEXR = None
    if OpenEXR is not None:
        try:
            with OpenEXR.File(str(p), separate_channels=True) as f:
                ch = f.channels()
                names = {k.split(".")[-1].upper(): k for k in ch}
                if all(c in names for c in "RGB"):
                    return np.stack([np.asarray(ch[names[c]].pixels, np.float32) for c in "RGB"], -1)
                raise SystemExit(f"unreadable {p}: channels {sorted(ch)}")
        except SystemExit:
            raise
        except Exception as e:  # noqa: BLE001
            raise SystemExit(f"unreadable {p}: {e}")
    im = cv2.imread(str(p), cv2.IMREAD_UNCHANGED)
    if im is None:
        raise SystemExit(f"unreadable {p} (OpenCV, and the OpenEXR module is not installed)")
    return im[..., :3][..., ::-1].astype(np.float32)   # BGR -> RGB


def lum(rgb: np.ndarray) -> np.ndarray:
    return np.maximum(rgb @ Y709, 1e-6)


def bbox_window(quad, w: int, h: int) -> dict:
    q = np.asarray(quad, np.float64)
    x0, x1 = np.clip(q[:, 0].min(), 0, w), np.clip(q[:, 0].max(), 0, w)
    y0, y1 = np.clip(q[:, 1].min(), 0, h), np.clip(q[:, 1].max(), 0, h)
    return {"shape": "rectangle", "cx": float((x0 + x1) / 2 / w), "cy": float((y0 + y1) / 2 / h),
            "w": float(max(x1 - x0, 1) / w), "h": float(max(y1 - y0, 1) / h)}


def window_mask(win: dict, w: int, h: int) -> np.ndarray:
    yy, xx = np.mgrid[0:h, 0:w]
    return (np.abs(xx / w - win["cx"]) <= win["w"] / 2 + FEATHER) & (np.abs(yy / h - win["cy"]) <= win["h"] / 2 + FEATHER)


def bootstrap(x: np.ndarray) -> tuple[float, float, float]:
    rng = np.random.default_rng(SEED)
    means = x[rng.integers(0, len(x), (DRAWS, len(x)))].mean(1)
    return float(x.mean()), float(np.quantile(means, 0.025)), float(np.quantile(means, 0.975))


# ---------------------------------------------------------------- part (3)
def cmd_composites(a) -> int:
    recipes = [json.loads(l) for l in (COMPOSITES / "recipes.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
    test = [r for r in recipes if r["split"] == "test"]
    tmp = Path(tempfile.mkdtemp(prefix="rudra_s24_gate_"))
    rows, clean = [], []
    try:
        for n, r in enumerate(test, 1):
            d = COMPOSITES / "test" / r["id"]
            L = gc.layers(r)
            H, W = L["matte"].shape
            win = bbox_window(r["pane"]["quad"], W, H) if r["pane"] else \
                {"shape": "rectangle", "cx": 0.5, "cy": 0.5, "w": 0.4, "h": 0.4}
            nf = L["base"].shape[0]
            jobs = [(i, amt) for i in range(nf) for amt in (1.0, 0.0)]
            with ThreadPoolExecutor(a.workers) as ex:
                list(ex.map(lambda j: run_master(a.exe, d / f"sdr_{j[0]:02d}.png", tmp / f"{r['id']}_{j[0]}_{j[1]}.exr",
                                                 win, j[1]), jobs))
            outside = ~window_mask(win, W, H)
            e_master, e_base, change = [], [], []
            for i in range(nf):
                m = read_exr(tmp / f"{r['id']}_{i}_1.0.exr")
                b = read_exr(tmp / f"{r['id']}_{i}_0.0.exr")
                truth = L["base"][i]
                full = truth + L["spec"][i]
                if r["pane"]:
                    sel = outside & (full.max(-1) > 0.01)
                    g = float(np.median((lum(m)[sel] / lum(full)[sel]))) if sel.any() else 1.0
                    vis = (L["matte"] > 0.5) & (L["spec"][i].max(-1) > 0.02 * np.maximum(truth.max(-1), 1e-3))
                    if not vis.any():
                        continue
                    yt = np.log2(lum(truth)[vis])
                    e_master.append(float(np.abs(np.log2(lum(m)[vis] / g) - yt).mean()))
                    e_base.append(float(np.abs(np.log2(lum(b)[vis] / g) - yt).mean()))
                else:
                    inside = ~outside
                    change.append(float(np.abs(np.log2(lum(b)[inside]) - np.log2(lum(m)[inside])).mean()))
            for f in tmp.glob(f"{r['id']}_*.exr"):
                f.unlink()
            if r["pane"] and e_master:
                rows.append({"id": r["id"], "err_master": float(np.mean(e_master)), "err_base": float(np.mean(e_base)),
                             "diff": float(np.mean(e_base) - np.mean(e_master)), "frames": len(e_master)})
            elif not r["pane"]:
                clean.append({"id": r["id"], "change_inside": float(np.mean(change))})
            print(f"  {n}/{len(test)} {r['id']}: " + (f"master {rows[-1]['err_master']:.3f}, Base {rows[-1]['err_base']:.3f} stop"
                                                      if r["pane"] and rows and rows[-1]["id"] == r["id"] else
                                                      f"no pane, Base vs master inside {clean[-1]['change_inside']:.3f} stop"
                                                      if not r["pane"] else "no visible reflection"), flush=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    diffs = np.array([x["diff"] for x in rows])
    mean, lo, hi = bootstrap(diffs)
    res = {"part": 3, "clips": len(rows), "mean_diff": mean, "ci95": [lo, hi], "pass": hi < 0,
           "err_master_mean": float(np.mean([x["err_master"] for x in rows])),
           "err_base_mean": float(np.mean([x["err_base"] for x in rows])),
           "clips_better": int((diffs < 0).sum()), "rows": rows, "no_pane": clean}
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "split_gate_composites.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    print(f"part (3): Base - master {mean:+.4f} stop [{lo:+.4f}, {hi:+.4f}] over {len(rows)} clips: "
          f"{'PASS' if res['pass'] else 'MISS'}")
    return 0


# ---------------------------------------------------------------- parts (4) and (6)
CENTRE = {"shape": "ellipse", "cx": 0.5, "cy": 0.5, "w": 0.4, "h": 0.4}


def first_frame_full(movie: Path, out: Path) -> None:
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(movie), "-frames:v", "1", str(out)], check=True)


def cmd_flicker(a) -> int:
    movies = sorted(p for p in Path(a.video).iterdir() if p.suffix.lower() in (".mp4", ".mov", ".mkv"))
    shots, times = [], []
    for movie in movies:
        tmp = Path(tempfile.mkdtemp(prefix="rudra_s24_flk_"))
        try:
            src = []
            for i, fr in enumerate(movie_frames(movie, a.width)):
                p = tmp / f"f{i:05d}.png"
                cv2.imwrite(str(p), fr[..., ::-1])
                src.append(p)
            jobs = [(p, amt) for p in src for amt in (1.0, 0.5)]
            with ThreadPoolExecutor(a.workers) as ex:
                list(ex.map(lambda j: run_master(a.exe, j[0], j[0].with_suffix(f".{j[1]}.exr"), CENTRE, j[1]), jobs))
            mt, ht = Meter(), Meter()
            for p in src:
                codes = cv2.imread(str(p))[..., ::-1]
                mt.add(codes, read_exr(p.with_suffix(".1.0.exr")))
                ht.add(codes, read_exr(p.with_suffix(".0.5.exr")))
            (tm, nm), (th, nh) = mt.p95(), ht.p95()
            ok = None if tm is None or th is None else (th <= tm + 0.01) and (th <= 0.10 or tm > 0.10)
            shots.append({"shot": movie.stem, "frames": len(src), "T_master": tm, "T_half": th, "pixels": nm, "pass": ok})
            # part (6): the split's own cost on one frame at the shot's own size
            full = tmp / "full.png"
            first_frame_full(movie, full)
            t1 = min(run_master(a.exe, full, tmp / "t1.exr", CENTRE, 1.0) for _ in range(3))
            t5 = min(run_master(a.exe, full, tmp / "t5.exr", CENTRE, 0.5) for _ in range(3))
            hgt = cv2.imread(str(full)).shape[0]
            times.append({"shot": movie.stem, "height": hgt, "s_master": t1, "s_half": t5, "s_split": t5 - t1})
            print(f"  {movie.stem}: T master {tm}, T 0.5 {th} -> {'PASS' if ok else 'MISS' if ok is False else 'no clipped still pixels'}; "
                  f"split {t5 - t1:+.2f} s/frame at {hgt}p", flush=True)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)
    measured = [s for s in shots if s["pass"] is not None]
    res = {"part": "4+6", "shots": shots, "times": times, "pass": bool(measured) and all(s["pass"] for s in measured),
           "unmeasured": [s["shot"] for s in shots if s["pass"] is None]}
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "split_gate_flicker.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    print(f"part (4): {'PASS' if res['pass'] else 'MISS'} on {len(measured)} shots"
          + (f"; not measurable (no clipped still pixels): {', '.join(res['unmeasured'])}" if res["unmeasured"] else ""))
    return 0


# ---------------------------------------------------------------- report
def cmd_report(a) -> int:
    c = json.loads((OUT / "split_gate_composites.json").read_text(encoding="utf-8"))
    f = json.loads((OUT / "split_gate_flicker.json").read_text(encoding="utf-8"))
    # 6 Dec: PowerShell's Tee-Object writes UTF-16; read either encoding (part (5) passed but was reported as a miss)
    raw = (OUT / "split_gate_native.txt").read_bytes() if (OUT / "split_gate_native.txt").exists() else b""
    native = raw.decode("utf-16", errors="replace") if raw[:2] in (b"\xff\xfe", b"\xfe\xff") else raw.decode("utf-8", errors="replace")
    p5 = "PASSED" in native and "FAILED" not in native
    lines = ["# Step 24: the manual-region split's gate (1.5)", "",
             "Registered: configs/experiments/step24_reflection_detector_1_5.json, amendment_2026_12_06_manual_region_gate. "
             "Parts (1) and (2) (an automatic detector) are not run in 1.5: none ships.", "",
             f"## (3) Base closer to the known base than the master: {'PASS' if c['pass'] else 'MISS'}", "",
             f"{c['clips']} test composites with a visible reflection. |log2 Y| error inside it: master {c['err_master_mean']:.3f}, "
             f"Base {c['err_base_mean']:.3f} stop. Base - master {c['mean_diff']:+.4f} stop, 95 % [{c['ci95'][0]:+.4f}, {c['ci95'][1]:+.4f}] "
             f"(pass: upper end below 0). Better on {c['clips_better']} of {c['clips']} clips.", ""]
    if c["no_pane"]:
        lines += [f"No-pane clips ({len(c['no_pane'])}, reported): Base vs master inside a centred window, mean "
                  f"{np.mean([x['change_inside'] for x in c['no_pane']]):.3f} stop.", ""]
    lines += [f"## (4) Flicker at Reflection 0.5: {'PASS' if f['pass'] else 'MISS'}", "",
              "| Shot | Frames | T master | T 0.5 | Pass |", "| --- | ---: | ---: | ---: | --- |"]
    for s in f["shots"]:
        fmt = lambda v: "-" if v is None else f"{v:.3f}"
        lines.append(f"| {s['shot']} | {s['frames']} | {fmt(s['T_master'])} | {fmt(s['T_half'])} | "
                     f"{'yes' if s['pass'] else 'no' if s['pass'] is False else 'not measurable'} |")
    lines += ["", f"## (5) Reflection 1 = the master bit for bit: {'PASS' if p5 else 'MISS or not run'}", "",
              "## (6) Time", "", "| Shot | Height | s/frame master | s/frame at 0.5 | the split |", "| --- | ---: | ---: | ---: | ---: |"]
    for t in f["times"]:
        lines.append(f"| {t['shot']} | {t['height']} | {t['s_master']:.2f} | {t['s_half']:.2f} | {t['s_split']:+.2f} |")
    verdict = c["pass"] and f["pass"] and p5
    lines += ["", f"## Verdict: {'Reflection ships as built' if verdict else 'Reflection ships marked Experimental (the miss above in the release notes)'}"]
    (OUT / "split_gate.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    (OUT / "split_gate.json").write_text(json.dumps({"part3": c["pass"], "part4": f["pass"], "part5": p5, "ships_as_built": verdict},
                                                    indent=1), encoding="utf-8")
    print("\n".join(lines))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("composites", "flicker", "report"))
    ap.add_argument("--exe", default=str(REPO / "build" / "native_gate_b" / "cli" / "Release" / "rudra-native.exe"))
    ap.add_argument("--video", default="D:\\video")
    ap.add_argument("--width", type=int, default=960)
    ap.add_argument("--workers", type=int, default=6)
    a = ap.parse_args(argv)
    return {"composites": cmd_composites, "flicker": cmd_flicker, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
