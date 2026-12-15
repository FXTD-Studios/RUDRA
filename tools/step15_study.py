#!/usr/bin/env python3
"""1.5 Step 15: clean skies, the study and the gate (configs/experiments/step15_clean_skies_1_5.json).

    python tools/step15_study.py backend                      # which banding index this machine measures with
    python tools/step15_study.py collect --split val [--shard 0/8]
    python tools/step15_study.py collect --split train --cap 600 [--shard 0/8]
    python tools/step15_study.py choose                        # val -> T, tau, scope; reports/step15/choose.md
    python tools/step15_study.py temporal                      # val camera-move clips (lossy) -> s
    python tools/step15_study.py freeze
    python tools/step15_study.py gate --video D:\\video         # check shots, re-encoded move clips, Meridian frames
    python tools/step15_study.py report [--write-registration]

The banding index: CAMBI from libvmaf through ffmpeg when the ffmpeg on PATH has the libvmaf filter, otherwise
tools/banding_index.py (own, after CAMBI's design). `backend` says which; the choice is written into every output
and `gate` refuses to use a different one from `collect`'s.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import time
import zlib
from collections import defaultdict
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))
import banding_index as bi  # noqa: E402
import step9_baselines as b9  # noqa: E402
import step10_baselines as s10  # noqa: E402
import step15_clean as cl  # noqa: E402
import step16_source_curve as sd  # noqa: E402

EXP = REPO / "configs" / "experiments" / "step15_clean_skies_1_5.json"
OUT = REPO / "reports" / "step15"
DETAIL_W, BAND_W = 960, 1920
DEBLOCK = ("off", "auto")         # the app's Clean compression: spp at the block-grid-chosen qp, or not
TAU_GRID = (0.0, 0.75, 1.5, 2.5)
S_GRID = (0.0, 0.25, 0.5)
LOSSY_CODECS = ("libx264", "libx265", "jpeg", "h264", "hevc")


# ================================================================================================ banding backends
def _has_libvmaf() -> bool:
    try:
        out = subprocess.run(["ffmpeg", "-hide_banner", "-filters"], capture_output=True, text=True, timeout=30).stdout
        return " libvmaf " in out
    except (OSError, subprocess.SubprocessError):
        return False


def backend() -> str:
    return os.environ.get("RUDRA_BANDING") or ("cambi" if _has_libvmaf() else "own")


def cambi_frames(planes: list[np.ndarray]) -> list[float]:
    """libvmaf CAMBI per frame on 10-bit PQ luma planes (chroma neutral), through ffmpeg."""
    h, w = planes[0].shape
    with tempfile.TemporaryDirectory() as t:
        raw = Path(t) / "y.yuv"
        with raw.open("wb") as f:
            neutral = np.full((h // 2, w // 2), 512, np.uint16)
            for y in planes:
                f.write(np.ascontiguousarray(y, np.uint16).tobytes())
                f.write(neutral.tobytes())
                f.write(neutral.tobytes())
        log = Path(t) / "v.json"
        logp = str(log).replace("\\", "/").replace(":", "\\\\:")
        for opts in ("name=cambi\\\\:eotf=pq", "name=cambi"):
            cmd = ["ffmpeg", "-hide_banner", "-v", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p10le", "-s", f"{w}x{h}",
                   "-i", str(raw), "-lavfi", f"split[a][b];[a][b]libvmaf=feature={opts}:log_fmt=json:log_path={logp}",
                   "-f", "null", "-"]
            r = subprocess.run(cmd, capture_output=True, text=True)
            if r.returncode == 0 and log.is_file():
                d = json.loads(log.read_text())
                return [float(fr["metrics"]["cambi"]) for fr in d["frames"]]
        raise RuntimeError(f"libvmaf CAMBI failed: {r.stderr[-500:]}")


def banding(planes: list[np.ndarray], which: str) -> list[float]:
    return cambi_frames(planes) if which == "cambi" else [bi.banding_index(p) for p in planes]


# ================================================================================================ helpers
def master(codes_float255: np.ndarray) -> np.ndarray:
    return s10.analytic((np.asarray(codes_float255, np.float64) / 255.0).astype(np.float32), True)


def even_size(img, width):
    h, w = img.shape[:2]
    nh = max(2, int(round(h * width / w)) // 2 * 2)
    return cv2.resize(img, (width, nh), interpolation=cv2.INTER_AREA)


def read_native(path: str) -> np.ndarray | None:
    im = cv2.imread(sd.P(path), cv2.IMREAD_COLOR)
    return None if im is None else im[..., ::-1].copy()


def at_width(rgb8: np.ndarray, width: int) -> np.ndarray:
    """The SDR at an analysis width, back in whole 8-bit codes (as an 8-bit delivery at that size would be)."""
    if rgb8.shape[1] == width:
        return rgb8
    return np.clip(np.rint(even_size(rgb8.astype(np.float32), width)), 0, 255).astype(np.uint8)


def read_sdr8(path: str, width: int, qp: int = 0) -> np.ndarray | None:
    im = read_native(path)
    return None if im is None else at_width(cl.spp(im, qp), width)


def settings_for(lossy: bool):
    """The grid one unit is measured on: deblock only matters when lossy; scope only when lossless."""
    if lossy:
        return [{"db": db, "tau": tau} for db in DEBLOCK for tau in TAU_GRID]
    return [{"db": "off", "tau": tau} for tau in TAU_GRID]


def sid(s) -> str:
    return f"db{s['db']}_tau{s['tau']:g}"


def unit_lossy(u) -> bool:
    rec, _ = sd.recipe_of(u)
    return bool(rec) and (rec.get("damage") or {}).get("codec", "none") not in ("none", None)


def _out(name, shard):
    OUT.mkdir(parents=True, exist_ok=True)
    return OUT / (f"{name}.jsonl" if shard is None else f"{name}_s{shard[0]}of{shard[1]}.jsonl")


def _done(p: Path) -> set:
    return {json.loads(l)["unit"] for l in p.read_text(encoding="utf-8").splitlines() if l.strip()} if p.exists() else set()


def _rows(pattern):
    last = {}
    for p in sorted(OUT.glob(pattern)):
        for l in p.read_text(encoding="utf-8").splitlines():
            if l.strip():
                r = json.loads(l)
                last[r["unit"]] = r
    return list(last.values())


# ================================================================================================ commands
def cmd_backend(a):
    b = backend()
    print(f"banding index backend: {b} ({'libvmaf CAMBI via ffmpeg' if b == 'cambi' else 'tools/banding_index.py, own'})")
    if b == "cambi":
        print("  check:", cambi_frames([np.full((216, 384), 500, np.uint16)]))
    return 0


def cmd_collect(a):
    if a.split not in ("train", "val"):
        sys.exit("collect reads the train and val splits only")
    which = backend()
    shard = sd._shard_of(a)
    out = _out(f"collect_{a.split}", shard)
    done = _done(out)
    units = []
    for src in sd.SOURCES:
        rs = sd.rows_of(src, a.split)
        units += rs[:a.cap] if a.cap else rs
    if shard:
        units = [u for u in units if zlib.crc32(str(u["unit"]).encode()) % shard[1] == shard[0]]
    todo = [u for u in units if u["unit"] not in done]
    t0, n = time.time(), 0
    with out.open("a", encoding="utf-8") as f:
        for u in todo:
            if a.budget and (time.time() - t0) / 60 > a.budget:
                break
            s, h = u["frames"][len(u["frames"]) // 2]
            lossy = unit_lossy(u)
            row = {"unit": u["unit"], "scene": u["scene"], "source": u["source"], "split": a.split, "lossy": lossy,
                   "backend": which}
            native = read_native(s)
            fr = sd.read_frame(s, h, u["primaries"], DETAIL_W)
            if native is None or fr is None:
                row["skipped"] = "unreadable"
            else:
                codes_d, true = fr
                qp = cl.auto_qp([native]) if lossy else 0
                row["qp"] = qp
                src = {"off": native, "auto": cl.spp(native, qp)}
                today_d = master(at_width(native, DETAIL_W).astype(np.float64))
                k = s10.fit(today_d @ b9.W2020, true @ b9.W2020, codes_d.max(-1))
                res = {}
                planes = [cl.pq_luma10(master(at_width(native, BAND_W).astype(np.float64)), False)]
                keys = ["today"]
                for st in settings_for(lossy):
                    cf = cl.clean(at_width(src[st["db"]], BAND_W), lossy=lossy, tau=st["tau"], scope="all8bit")
                    planes.append(cl.pq_luma10(master(cf), True))
                    keys.append(sid(st))
                for key, bval in zip(keys, banding(planes, which)):
                    res[key] = {"band": round(bval, 5)}
                if k is not None:
                    m = codes_d.max(-1)
                    r0 = b9.score((today_d * k) @ b9.W2020, true @ b9.W2020, m)
                    res["today"].update({"pu_-3ev": r0["pu_-3ev"], "pu_+3ev": r0["pu_+3ev"]})
                    for st in settings_for(lossy):
                        cf = cl.clean(at_width(src[st["db"]], DETAIL_W), lossy=lossy, tau=st["tau"], scope="all8bit",
                                      width_for_radius=DETAIL_W)
                        r = b9.score((master(cf) * k) @ b9.W2020, true @ b9.W2020, m)
                        res[sid(st)].update({"pu_-3ev": r["pu_-3ev"], "pu_+3ev": r["pu_+3ev"]})
                row["res"] = res
            f.write(json.dumps(row) + "\n")
            f.flush()
            n += 1
    left = len(todo) - n
    print(f"{a.split}{'' if not shard else f' shard {shard[0]}/{shard[1]}'}: {n} units this run, "
          + ("all units collected" if left == 0 else f"{left} left: run again"), flush=True)
    return 0


def _summ(rows, key):
    b = [r["res"][key]["band"] - r["res"]["today"]["band"] for r in rows if key in r["res"]]
    p3 = [r["res"][key]["pu_-3ev"] - r["res"]["today"]["pu_-3ev"] for r in rows if key in r["res"] and "pu_-3ev" in r["res"][key]]
    p3p = [r["res"][key]["pu_+3ev"] - r["res"]["today"]["pu_+3ev"] for r in rows if key in r["res"] and "pu_+3ev" in r["res"][key]]
    m = lambda v: float(np.mean(v)) if v else None
    return {"band": m(b), "pu_-3": m(p3), "pu_+3": m(p3p), "n": len(b)}


def cmd_choose(a):
    va = [r for r in _rows("collect_val*.jsonl") if "res" in r]
    tr = [r for r in _rows("collect_train*.jsonl") if "res" in r]
    if not va:
        sys.exit("collect val first")
    backs = {r["backend"] for r in va + tr}
    if len(backs) != 1:
        sys.exit(f"mixed banding backends in the collection: {backs}")
    lossy_va, clean_va = [r for r in va if r["lossy"]], [r for r in va if not r["lossy"]]
    ok = lambda s: s["pu_-3"] is not None and s["pu_-3"] >= -0.05 and s["pu_+3"] >= -0.05
    L = ["# Step 15 development (val chooses; train reported)", "", f"Banding backend: {backs.pop()}. Val units: "
         f"{len(lossy_va)} lossy, {len(clean_va)} lossless; train units {len(tr)}.", "",
         "## Lossy units (the app's deblock off / auto x deband tau)", "", "| setting | val banding vs today | val PU -3 | val PU +3 | train banding |",
         "|---|---|---|---|---|"]
    lossy_tab = {}
    for db in DEBLOCK:
        for tau in TAU_GRID:
            k = sid({"db": db, "tau": tau})
            sv, st = _summ(lossy_va, k), _summ([r for r in tr if r["lossy"]], k)
            lossy_tab[k] = sv
            L.append(f"| {k} | {sv['band']:+.4f} | {sv['pu_-3']:+.3f} | {sv['pu_+3']:+.3f} | {st['band'] if st['band'] is None else round(st['band'], 4)} |")
    pick_lossy = min((k for k, s in lossy_tab.items() if ok(s)), key=lambda k: (round(lossy_tab[k]["band"], 6), k))
    L += ["", "## Lossless units (deband tau; scope 'every 8-bit source' if it helps)", "",
          "| setting | val banding vs today | val PU -3 | val PU +3 |", "|---|---|---|---|"]
    clean_tab = {}
    for tau in TAU_GRID:
        k = sid({"db": "off", "tau": tau})
        sv = _summ(clean_va, k)
        clean_tab[k] = sv
        L.append(f"| {k} | {sv['band']:+.4f} | {sv['pu_-3']:+.3f} | {sv['pu_+3']:+.3f} |")
    db_l, tau_l = pick_lossy.split("_tau")[0][2:], float(pick_lossy.split("_tau")[1])
    k_same = sid({"db": "off", "tau": tau_l})
    scope = "all8bit" if (tau_l > 0 and ok(clean_tab[k_same]) and clean_tab[k_same]["band"] < clean_tab["dboff_tau0"]["band"]) else "lossy"
    ch = {"deblock": db_l, "tau": tau_l, "scope": scope, "s": None, "backend": va[0]["backend"], "lossy_table": lossy_tab,
          "lossless_table": clean_tab, "date": time.strftime("%Y-%m-%d")}
    (OUT / "choice.json").write_text(json.dumps(ch, indent=1), encoding="utf-8")
    L += ["", f"**Chosen: deblock {db_l}, tau = {tau_l:g}, scope = {scope}** (lowest val banding with val PU21 no more than "
              f"0.05 dB below today's; the scope widens to every 8-bit source only if the same tau lowers banding on "
              f"the lossless val units within that guard). Dither on in every cleaned setting. s: run `temporal`."]
    (OUT / "choose.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    return 0


def cmd_temporal(a):
    """s on the val lossy move clips (amendment_2026_12_03_temporal): flicker over every frame (960 wide), PU21 at
    -3/+3 EV on the middle frame (960 wide) and the banding index on the middle frame (1920 wide), each minus today's;
    candidates within the PU21 guard and no flickerier than s = 0; lowest banding; ties to the weaker s."""
    import step10_flicker as fl
    ch = json.loads((OUT / "choice.json").read_text(encoding="utf-8"))
    which = ch["backend"]
    if backend() != which:
        sys.exit(f"this machine's banding backend is {backend()}, the collection's is {which}")
    clips = [u for u in sd.rows_of("moves", "val") if unit_lossy(u)]
    rows_path = OUT / "temporal_clips.jsonl"
    done = {json.loads(l)["unit"] for l in rows_path.read_text(encoding="utf-8").splitlines() if l.strip()} if rows_path.exists() else set()
    t0 = time.time()
    with rows_path.open("a", encoding="utf-8") as f:
        for u in clips:
            if u["unit"] in done:
                continue
            if getattr(a, "budget", 0) and (time.time() - t0) / 60 > a.budget:
                print("budget reached: run again to go on", flush=True)
                return 0
            pairs = [(p, h, read_native(p)) for p, h in _all_frames(u)]
            pairs = [t for t in pairs if t[2] is not None]
            row = {"unit": u["unit"], "scene": u["scene"], "backend": which}
            if not pairs:
                row["skipped"] = "unreadable"
                f.write(json.dumps(row) + "\n")
                continue
            natives = [t[2] for t in pairs]
            mid = len(pairs) // 2
            qp = cl.auto_qp(natives[:: max(1, len(natives) // 5)][:5]) if ch["deblock"] == "auto" else 0
            debl = [cl.spp(n, qp) for n in natives] if qp else natives
            fr = sd.read_frame(pairs[mid][0], pairs[mid][1], u["primaries"], DETAIL_W)
            today_d = master(at_width(natives[mid], DETAIL_W).astype(np.float64))
            k = None
            if fr is not None:
                codes_d, true = fr
                k = s10.fit(today_d @ b9.W2020, true @ b9.W2020, codes_d.max(-1))
            res = {}
            if k is not None:
                m = codes_d.max(-1)
                r0 = b9.score((today_d * k) @ b9.W2020, true @ b9.W2020, m)
                res["today"] = {"pu_-3ev": r0["pu_-3ev"], "pu_+3ev": r0["pu_+3ev"]}
            planes = [cl.pq_luma10(master(at_width(natives[mid], BAND_W).astype(np.float64)), False)]
            for s in S_GRID:
                tf, meter, e = cl.Temporal(s), fl.Meter(), {}
                for i, d in enumerate(debl):
                    cf = cl.clean(at_width(d, DETAIL_W), lossy=True, tau=ch["tau"], scope="any", temporal=tf,
                                  width_for_radius=DETAIL_W)
                    meter.add(at_width(natives[i], DETAIL_W), master(cf))
                    if i == mid and k is not None:
                        r = b9.score((master(cf) * k) @ b9.W2020, true @ b9.W2020, m)
                        e.update({"pu_-3ev": r["pu_-3ev"], "pu_+3ev": r["pu_+3ev"]})
                p95, _ = meter.p95()
                e["t_p95"] = p95
                tb = cl.Temporal(s)
                for i in range(mid + 1):
                    cb = cl.clean(at_width(debl[i], BAND_W), lossy=True, tau=ch["tau"], scope="any", temporal=tb)
                planes.append(cl.pq_luma10(master(cb), True))
                res[f"s{s:g}"] = e
            bands = banding(planes, which)
            res.setdefault("today", {})["band"] = round(bands[0], 5)
            for s, bv in zip(S_GRID, bands[1:]):
                res[f"s{s:g}"]["band"] = round(bv, 5)
            row["res"] = res
            f.write(json.dumps(row) + "\n")
            f.flush()
            print(f"{u['unit']}: done", flush=True)
    rows = [json.loads(l) for l in rows_path.read_text(encoding="utf-8").splitlines() if l.strip()]
    rows = [r for r in rows if "res" in r]
    mean = lambda v: float(np.mean(v)) if v else None
    tab = []
    for s in S_GRID:
        key = f"s{s:g}"
        tab.append({"s": s, "clips": len(rows),
                    "t_p95_mean": mean([r["res"][key]["t_p95"] for r in rows if r["res"][key].get("t_p95") is not None]),
                    "band": mean([r["res"][key]["band"] - r["res"]["today"]["band"] for r in rows]),
                    "pu_-3": mean([r["res"][key]["pu_-3ev"] - r["res"]["today"]["pu_-3ev"] for r in rows if "pu_-3ev" in r["res"]["today"]]),
                    "pu_+3": mean([r["res"][key]["pu_+3ev"] - r["res"]["today"]["pu_+3ev"] for r in rows if "pu_+3ev" in r["res"]["today"]])})
    base = tab[0]["t_p95_mean"]
    good = [t for t in tab if t["pu_-3"] is not None and t["pu_-3"] >= -0.05 and t["pu_+3"] >= -0.05
            and t["t_p95_mean"] is not None and base is not None and t["t_p95_mean"] <= base + 1e-9]
    pick = min(good, key=lambda t: (round(t["band"], 6), t["s"]))["s"] if good else 0.0
    ch["s"] = pick
    ch["temporal_table"] = tab
    ch["temporal_rule"] = "amendment_2026_12_03_temporal"
    (OUT / "choice.json").write_text(json.dumps(ch, indent=1), encoding="utf-8")
    L = ["", "## Temporal denoise s (val lossy move clips; amendment_2026_12_03_temporal)", "",
         "| s | flicker T p95 | banding vs today | PU -3 | PU +3 |", "|---|---|---|---|---|"]
    fm = lambda v, f: "n/a" if v is None else format(v, f)
    L += [f"| {t['s']:g} | {fm(t['t_p95_mean'], '.4f')} | {fm(t['band'], '+.4f')} | {fm(t['pu_-3'], '+.3f')} | "
          f"{fm(t['pu_+3'], '+.3f')} |" for t in tab]
    L += ["", f"**Chosen s = {pick:g}** ({len(rows)} clips)."]
    md = OUT / "choose.md"
    txt = md.read_text(encoding="utf-8").split("\n## Temporal denoise")[0].rstrip("\n") + "\n"
    md.write_text(txt + "\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    return 0


def _all_frames(u):
    """Every frame of a moves clip (rows_of keeps 3 for detection; the denoise needs them in order)."""
    man = Path(sd.P(sd.CORPUS + "\\moves\\video_manifest_split.jsonl"))
    for l in man.read_text(encoding="utf-8").splitlines():
        if l.strip():
            r = json.loads(l)
            if r.get("clip_id") == u["unit"]:
                return list(zip(r["sdr_frames"], r["hdr_frames"]))
    return u["frames"]


def cmd_freeze(a):
    ch = json.loads((OUT / "choice.json").read_text(encoding="utf-8"))
    if ch.get("s") is None:
        sys.exit("run `temporal` first")
    reg = json.loads(EXP.read_text(encoding="utf-8"))
    fz = {k: ch[k] for k in ("deblock", "tau", "scope", "s", "backend")}
    if reg.get("frozen_choice") and {k: reg["frozen_choice"][k] for k in fz} != fz:
        sys.exit("a different choice is already frozen: stop and look into it before going on")
    reg.setdefault("frozen_choice", {**fz, "frozen": time.strftime("%Y-%m-%d"),
                                     "note": "chosen on train/val only, before any check-shot, Meridian or re-encoded clip scoring"})
    EXP.write_text(json.dumps(reg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print("frozen:", fz)
    return 0


def _frozen():
    fz = json.loads(EXP.read_text(encoding="utf-8")).get("frozen_choice")
    if not fz:
        sys.exit("no frozen choice: run choose, temporal, review, then freeze")
    if backend() != fz["backend"]:
        sys.exit(f"this machine measures banding with {backend()}, the study used {fz['backend']}")
    return fz


def movie_frames(mv: Path, width: int, qp: int = 0):
    """Every frame of a movie as RGB at `width`, cleaned first by spp at its own size when qp > 0 (as the app's copy)."""
    probe = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height",
                            "-of", "csv=p=0", str(mv)], capture_output=True, text=True, check=True).stdout.split(",")
    w0, h0 = int(probe[0]), int(probe[1])
    h = max(2, int(round(h0 * width / w0)) // 2 * 2)
    vf = (f"spp=quality=3:qp={qp}," if qp > 0 else "") + f"scale={width}:{h}:flags=area,format=rgb24"
    p = subprocess.Popen(["ffmpeg", "-v", "error", "-i", str(mv), "-vf", vf, "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
                         stdout=subprocess.PIPE)
    n = width * h * 3
    while True:
        b = p.stdout.read(n)
        if len(b) < n:
            break
        yield np.frombuffer(b, np.uint8).reshape(h, width, 3).copy()
    p.wait()


def movie_auto_qp(mv: Path) -> int:
    """The app's probe: 5 frames across the shot, at their own size."""
    dur = float(subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", str(mv)],
                               capture_output=True, text=True, check=True).stdout.strip() or 0)
    frames = []
    for i in range(5):
        t = dur * (i + 0.5) / 5
        r = subprocess.run(["ffmpeg", "-v", "error", "-ss", f"{t:.3f}", "-i", str(mv), "-frames:v", "1", "-f", "rawvideo",
                            "-pix_fmt", "rgb24", "-"], capture_output=True, check=True).stdout
        probe = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height",
                                "-of", "csv=p=0", str(mv)], capture_output=True, text=True, check=True).stdout.split(",")
        w0, h0 = int(probe[0]), int(probe[1])
        if len(r) >= w0 * h0 * 3:
            frames.append(np.frombuffer(r[:w0 * h0 * 3], np.uint8).reshape(h0, w0, 3))
    return cl.auto_qp(frames) if frames else 0


def _x264(frames8: list[np.ndarray], bpp: float) -> list[np.ndarray]:
    h, w = frames8[0].shape[:2]
    kbps = max(50, int(round(bpp * w * h * 24 / 1000.0)))
    with tempfile.TemporaryDirectory() as t:
        raw = Path(t) / "in.rgb"
        raw.write_bytes(b"".join(np.ascontiguousarray(f).tobytes() for f in frames8))
        enc = Path(t) / "o.mkv"
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{w}x{h}", "-r", "24",
                        "-i", str(raw), "-c:v", "libx264", "-preset", "medium", "-b:v", f"{kbps}k", "-pix_fmt", "yuv420p",
                        str(enc)], check=True)
        out = subprocess.run(["ffmpeg", "-v", "error", "-i", str(enc), "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
                             capture_output=True, check=True).stdout
    arr = np.frombuffer(out, np.uint8).reshape(-1, h, w, 3)
    return [a.copy() for a in arr]


def cmd_gate(a):
    fz = _frozen()
    import step10_flicker as fl
    which = fz["backend"]
    res: dict = {"choice": fz, "backend": which}
    # (1) + (4) check shots
    reg10 = json.loads((REPO / "configs" / "experiments" / "step10_time_aware_residual_1_5.json").read_text(encoding="utf-8"))
    frozen = {r["shot"]: r["sha256"] for r in reg10["baselines_measured"]["check_shots"]["shots"]}
    shots = []
    for name in sorted(frozen):
        mv = Path(a.video) / name
        if hashlib.sha256(mv.read_bytes()).hexdigest() != frozen[name]:
            sys.exit(f"{name} is not the frozen check shot")
        qp = movie_auto_qp(mv) if fz["deblock"] == "auto" else 0     # D:/video shots are 8-bit H.264 / HEVC: lossy
        frames = list(movie_frames(mv, BAND_W))
        cleaned_src = list(movie_frames(mv, BAND_W, qp)) if qp > 0 else frames
        tf = cl.Temporal(fz["s"])
        m_today, m_clean = fl.Meter(), fl.Meter()
        p_today, p_clean, p_dith = [], [], []
        step = max(1, len(frames) // 24)
        off_identical = True
        for i, (fr, fc) in enumerate(zip(frames, cleaned_src)):
            today = master(fr.astype(np.float64))
            cf = cl.clean(fc, lossy=True, tau=fz["tau"], scope=fz["scope"], temporal=tf)
            mc = master(cf)
            m_today.add(fr, today)
            m_clean.add(fr, mc)
            if i % step == 0:
                p_today.append(cl.pq_luma10(today, False))
                p_clean.append(cl.pq_luma10(mc, True, frame=i))
                p_dith.append(cl.pq_luma10(today, True, frame=i))
                off = master(cl.clean(fr, lossy=True, tau=0, scope="lossy"))
                off_identical &= bool(np.array_equal(off, today))
        bt, bc, bd = banding(p_today, which), banding(p_clean, which), banding(p_dith, which)
        (ft, _), (fc, _) = m_today.p95(), m_clean.p95()
        shots.append({"shot": name, "qp": qp, "band_today": float(np.mean(bt)), "band_clean": float(np.mean(bc)),
                      "band_dither_only": float(np.mean(bd)),
                      "t_today": ft, "t_clean": fc, "off_identical": off_identical})
        print(json.dumps(shots[-1]), flush=True)
    res["check_shots"] = shots
    # (2) re-encoded camera-move test clips
    clips = []
    for u in sd.rows_of("moves", "test"):
        fr8 = [read_sdr8(p, BAND_W) for p, _ in _all_frames(u)]
        fr8 = [x for x in fr8 if x is not None]
        if not fr8:
            continue
        for bpp in (0.05, 0.12):
            enc = _x264(fr8, bpp)
            tf = cl.Temporal(fz["s"])
            qp = cl.auto_qp(enc[:: max(1, len(enc) // 5)][:5]) if fz["deblock"] == "auto" else 0
            pt = [cl.pq_luma10(master(f.astype(np.float64)), False) for f in enc]
            pc = [cl.pq_luma10(master(cl.clean(cl.spp(f, qp), lossy=True, tau=fz["tau"], scope=fz["scope"], temporal=tf)),
                               True, frame=i) for i, f in enumerate(enc)]
            pd = [cl.pq_luma10(master(f.astype(np.float64)), True, frame=i) for i, f in enumerate(enc)]
            clips.append({"clip": u["unit"], "bpp": bpp, "band_today": float(np.mean(banding(pt, which))),
                          "band_clean": float(np.mean(banding(pc, which))), "band_dither_only": float(np.mean(banding(pd, which)))})
        print(json.dumps(clips[-2:]), flush=True)
    res["reencoded"] = clips
    # (3) detail on the frozen frames, as the app runs them (lossless PNG) and with the lossy branch forced on
    items = [it for it in json.loads((REPO / "configs" / "compare_set_step10.json").read_text(encoding="utf-8"))["items"]
             if it["kind"] in ("meridian", "moves")]
    det = []
    for it in items:
        fr = sd.read_frame(it["sdr_path"], it["hdr_path"], "2020" if it["kind"] == "meridian" else "709", DETAIL_W)
        if fr is None:
            continue
        codes, true = fr
        c8 = np.rint(codes * 255.0)
        today = master(c8)
        k = s10.fit(today @ b9.W2020, true @ b9.W2020, codes.max(-1))
        if k is None:
            continue
        row = {"kind": it["kind"], "shot": it["shot"], "today": b9.score((today * k) @ b9.W2020, true @ b9.W2020, codes.max(-1))}
        native = read_native(it["sdr_path"])
        for name, lossy in (("app", False), ("lossy", True)):
            qp = cl.auto_qp([native]) if (lossy and fz["deblock"] == "auto" and native is not None) else 0
            src = at_width(cl.spp(native, qp), DETAIL_W) if qp > 0 else c8
            if src.shape[:2] != c8.shape[:2]:
                src = c8
            cf = cl.clean(src, lossy=lossy, tau=fz["tau"], scope=fz["scope"], width_for_radius=DETAIL_W)
            row[name] = b9.score((master(cf) * k) @ b9.W2020, true @ b9.W2020, codes.max(-1))
        det.append({k2: (v if not isinstance(v, dict) else {m: v[m] for m in ("pu_-3ev", "pu_+3ev")}) for k2, v in row.items()})
    res["detail"] = det
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "gate.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    print(f"gate measured: {len(shots)} shots, {len(clips)} re-encoded clips, {len(det)} frozen frames")
    return 0


def cmd_report(a):
    res = json.loads((OUT / "gate.json").read_text(encoding="utf-8"))
    fz = res["choice"]
    sh = res["check_shots"]
    b1 = s10.cluster_bootstrap({s["shot"]: [s["band_clean"] - s["band_today"]] for s in sh})
    b2 = s10.cluster_bootstrap({c["clip"]: [x["band_clean"] - x["band_today"] for x in res["reencoded"] if x["clip"] == c["clip"]]
                                for c in res["reencoded"]})
    out = {}
    for name in ("app", "lossy"):
        for m in ("pu_-3ev", "pu_+3ev"):
            dd = defaultdict(list)
            for r in res["detail"]:
                if r["kind"] == "meridian":
                    dd[r["shot"]].append(r[name][m] - r["today"][m])
            out[f"{name}/{m}"] = s10.cluster_bootstrap(dd)
    b1d = s10.cluster_bootstrap({s["shot"]: [s["band_clean"] - s["band_dither_only"]] for s in sh})
    b2d = s10.cluster_bootstrap({c["clip"]: [x["band_clean"] - x["band_dither_only"] for x in res["reencoded"] if x["clip"] == c["clip"]]
                                 for c in res["reencoded"]})
    flick_ok = all((s["t_clean"] is None) or (s["t_today"] is not None and s["t_clean"] <= s["t_today"] + 0.01 and
                   (s["t_today"] > 0.10 or s["t_clean"] <= 0.10)) for s in sh)
    parts = [b1[2] < 0, b2[2] < 0, all(v[1] > -0.1 for v in out.values()), flick_ok, all(s["off_identical"] for s in sh)]
    fmt = lambda t: f"{t[0]:+.4f} [{t[1]:+.4f}, {t[2]:+.4f}]"
    L = ["# Step 15 gate", "", f"Frozen: deblock {fz['deblock']}, tau = {fz['tau']:g}, scope = {fz['scope']}, s = {fz['s']:g}; "
         f"banding backend {res['backend']}.", "", "| part | result | needs |", "|---|---|---|",
         f"| (1) banding, check shots (clean minus today) | {fmt(b1)} | upper end < 0 |",
         f"| (2) banding, re-encoded move test clips | {fmt(b2)} | upper end < 0 |"]
    L += [f"| (3) detail {k} | {fmt(v)} | lower end > -0.1 |" for k, v in out.items()]
    L += [f"| (4) flicker | " + ", ".join(f"{s['shot']} {s['t_today'] if s['t_today'] is None else round(s['t_today'], 3)}"
                                          f"->{s['t_clean'] if s['t_clean'] is None else round(s['t_clean'], 3)}" for s in sh)
          + f" | +0.01 at most, 0.10 kept |",
          f"| (5) clean-up off = today, bit for bit | {all(s['off_identical'] for s in sh)} | true |",
          "| (6) same output | by construction (hashed dither); tests | true |", "",
          "Reported: the clean-up's own share (cleaned and dithered minus today with dither only): "
          f"check shots {fmt(b1d)}, re-encoded clips {fmt(b2d)}.", "",
          f"**Gate: {'passes' if all(parts) else 'does not pass'}.**"]
    (OUT / "gate.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    if a.write_registration:
        reg = json.loads(EXP.read_text(encoding="utf-8"))
        reg[f"result_{time.strftime('%Y_%m_%d')}"] = {"tool": "tools/step15_study.py report", "gate_pass": all(parts),
                                                      "banding_check_shots": b1, "banding_reencoded": b2, "detail": out,
                                                      "flicker_ok": flick_ok}
        EXP.write_text(json.dumps(reg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--path-map", action="append", default=[])
    ap.add_argument("--corpus", default=sd.CORPUS)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("backend")
    c = sub.add_parser("collect"); c.add_argument("--split", required=True); c.add_argument("--shard")
    c.add_argument("--cap", type=int, default=0); c.add_argument("--budget", type=float, default=0.0)
    sub.add_parser("choose"); sub.add_parser("temporal"); sub.add_parser("freeze")
    g = sub.add_parser("gate"); g.add_argument("--video", default="D:\\video")
    r = sub.add_parser("report"); r.add_argument("--write-registration", action="store_true")
    a = ap.parse_args(argv)
    sd.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    s10.MAPS[:] = sd.MAPS
    sd.CORPUS = a.corpus
    return {"backend": cmd_backend, "collect": cmd_collect, "choose": cmd_choose, "temporal": cmd_temporal,
            "freeze": cmd_freeze, "gate": cmd_gate, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
