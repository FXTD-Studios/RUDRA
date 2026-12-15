#!/usr/bin/env python3
"""1.5 Step 27: flat skies, the study and the gate (configs/experiments/step27_flat_skies_1_5.json).

    python tools/step27_study.py backend
    python tools/step27_study.py collect --split val [--shard 0/8]          # analytic: settings x val units
    python tools/step27_study.py collect --split train --cap 150 [--shard]  # reported only
    python tools/step27_study.py choose                                     # tau_flat, frac, scope -> reports/step27
    python tools/step27_study.py aces --cli <rudra-native.exe> --package <pkg> [--device cuda] [--cap 60]
    python tools/step27_study.py choose-aces                                # none / before / after
    python tools/step27_study.py freeze
    python tools/step27_study.py gate --video D:\\video [--cli ... --package ...]
    python tools/step27_study.py report [--write-registration]

Frames are decoded as the app decodes them: an 8-bit source as 8-bit codes, a 10-bit or deeper one at 16 bits
(the app's rgb48 PNG). The banding index is Step 15's backend on the undithered PQ 10-bit master in both arms.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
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
import step9_baselines as b9  # noqa: E402
import step10_baselines as s10  # noqa: E402
import step15_clean as cl  # noqa: E402
import step15_study as s15  # noqa: E402
import step16_source_curve as sd  # noqa: E402
import step27_flat_skies as fs  # noqa: E402

EXP = REPO / "configs" / "experiments" / "step27_flat_skies_1_5.json"
OUT = REPO / "reports" / "step27"
DETAIL_W, BAND_W = 960, 1920
TAU_FLAT = (1.5, 2.25, 3.0)
FRAC = (0.7, 0.85)
TAU_PQ = (3.0, 6.0)
GUARD = -0.05
SEED = 20261210


def settings():
    """today (Step 15: tau_flat = tau) first, then the grid; ties go to the weaker (lower tau_flat, higher frac)."""
    out = [{"tau_flat": 1.5, "frac": 0.7}]
    out += [{"tau_flat": t, "frac": f} for t in TAU_FLAT[1:] for f in FRAC]
    return out


def sid(s) -> str:
    return "today" if s["tau_flat"] == fs.TAU else f"tf{s['tau_flat']:g}_fr{s['frac']:g}"


def weaker_key(k: str):
    if k == "today":
        return (0.0, 0.0)
    t, f = k[2:].split("_fr")
    return (float(t), -float(f))


def master(codes255: np.ndarray) -> np.ndarray:
    return s15.master(codes255)


def band_planes(planes, which):
    return s15.banding(planes, which)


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


def unit_bpp(u) -> float:
    rec, _ = sd.recipe_of(u)
    dmg = (rec or {}).get("damage") or {}
    for k in ("bpp", "bits_per_pixel"):
        if isinstance(dmg.get(k), (int, float)) and dmg[k] > 0:
            return float(dmg[k])
    return 0.10


def x265_10bit(rgb8: np.ndarray, bpp: float) -> np.ndarray:
    """One frame through libx265 main10 at `bpp`, decoded at 16 bits -> float 8-bit code units (the app's view of a
    10-bit lossy source)."""
    h, w = rgb8.shape[:2]
    kbps = max(50, int(round(bpp * w * h * 24 / 1000.0)))
    with tempfile.TemporaryDirectory() as t:
        raw = Path(t) / "in.rgb"
        raw.write_bytes(np.ascontiguousarray(rgb8, np.uint8).tobytes())
        enc = Path(t) / "o.mkv"
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{w}x{h}", "-r", "24",
                        "-i", str(raw), "-c:v", "libx265", "-x265-params", "log-level=error", "-b:v", f"{kbps}k",
                        "-pix_fmt", "yuv420p10le", str(enc)], check=True)
        out = subprocess.run(["ffmpeg", "-v", "error", "-i", str(enc), "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"],
                             capture_output=True, check=True).stdout
    return np.frombuffer(out, np.uint16)[:h * w * 3].reshape(h, w, 3).astype(np.float64) * (255.0 / 65535.0)


def at_width_f(codes: np.ndarray, width: int) -> np.ndarray:
    """Float codes at an analysis width (area), not rounded: a deep source keeps its fractions."""
    if codes.shape[1] == width:
        return np.asarray(codes, np.float64)
    return s15.even_size(np.asarray(codes, np.float32), width).astype(np.float64)


# ================================================================================================ collect (analytic)
def _measure(cands: dict, true, k, codes_m, which, width_band):
    """cands: key -> (codes at BAND_W, codes at DETAIL_W). Banding (undithered), flat block grid, PU21."""
    keys = list(cands)
    planes = [cl.pq_luma10(master(cands[key][0]), False) for key in keys]
    bands = band_planes(planes, which)
    flat = fs.flat_mask(cands["raw"][0] if "raw" in cands else cands[keys[0]][0], 0.7)
    res = {}
    for key, bval in zip(keys, bands):
        g = fs.flat_block_grid(fs.pq_y_float(master(cands[key][0])), flat)
        res[key] = {"band": round(float(bval), 5), "fbg": None if g != g else round(g, 5)}
        if k is not None:
            r = b9.score((master(cands[key][1]) * k) @ b9.W2020, true @ b9.W2020, codes_m)
            res[key].update({"pu_-3ev": r["pu_-3ev"], "pu_+3ev": r["pu_+3ev"]})
    return res


def cmd_collect(a):
    if a.split not in ("train", "val"):
        sys.exit("collect reads the train and val splits only")
    which = s15.backend()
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
            lossy = s15.unit_lossy(u)
            row = {"unit": u["unit"], "scene": u["scene"], "source": u["source"], "split": a.split, "lossy": lossy,
                   "backend": which}
            native = s15.read_native(s)
            fr = sd.read_frame(s, h, u["primaries"], DETAIL_W)
            if native is None or fr is None:
                row["skipped"] = "unreadable"
                f.write(json.dumps(row) + "\n")
                continue
            codes_d, true = fr
            qp = cl.auto_qp([native]) if lossy else 0
            row["qp"] = qp
            base = cl.spp(native, qp) if qp > 0 else native               # today's deblock (Step 15), both arms
            today_d = master(s15.at_width(native, DETAIL_W).astype(np.float64))
            k = s10.fit(today_d @ b9.W2020, true @ b9.W2020, codes_d.max(-1))
            m = codes_d.max(-1)
            # 8-bit: every setting (today = Step 15)
            cands = {"raw": (s15.at_width(native, BAND_W).astype(np.float64), s15.at_width(native, DETAIL_W).astype(np.float64))}
            for st in settings():
                cands[sid(st)] = tuple(fs.clean(s15.at_width(base, wd).astype(np.float64), bits=8, lossy=lossy,
                                                tau_flat=st["tau_flat"], frac=st["frac"], scope="8bit", width_for_radius=wd)
                                       for wd in (BAND_W, DETAIL_W))
            row["res"] = _measure(cands, true, k, m, which, BAND_W)
            # deep proxy (lossy units): the 8-bit SDR re-encoded as 10-bit HEVC and decoded at 16 bits
            if lossy:
                deep = x265_10bit(native, unit_bpp(u))
                dc = {"raw": (at_width_f(deep, BAND_W), at_width_f(deep, DETAIL_W))}
                for st in settings():
                    dc[sid(st)] = tuple(fs.clean(at_width_f(deep, wd), bits=16, lossy=True, tau_flat=st["tau_flat"],
                                                 frac=st["frac"], scope="all", width_for_radius=wd) for wd in (BAND_W, DETAIL_W))
                row["deep"] = _measure(dc, true, k, m, which, BAND_W)
            f.write(json.dumps(row) + "\n")
            f.flush()
            n += 1
    left = len(todo) - n
    print(f"{a.split}{'' if not shard else f' shard {shard[0]}/{shard[1]}'}: {n} units this run, "
          + ("all units collected" if left == 0 else f"{left} left: run again"), flush=True)
    return 0


def _summ(rows, key, part="res", ref="today"):
    def d(m):
        return [r[part][key][m] - r[part][ref][m] for r in rows
                if part in r and key in r[part] and r[part][key].get(m) is not None and r[part][ref].get(m) is not None]
    mean = lambda v: float(np.mean(v)) if v else None
    return {"band": mean(d("band")), "fbg": mean(d("fbg")), "pu_-3": mean(d("pu_-3ev")), "pu_+3": mean(d("pu_+3ev")),
            "n": len(d("band"))}


def _ok(s):
    return s["band"] is not None and s["pu_-3"] is not None and s["pu_-3"] >= GUARD and s["pu_+3"] >= GUARD


def cmd_choose(a):
    va = [r for r in _rows("collect_val*.jsonl") if "res" in r]
    tr = [r for r in _rows("collect_train*.jsonl") if "res" in r]
    if not va:
        sys.exit("collect val first")
    backs = {r["backend"] for r in va + tr}
    if len(backs) != 1:
        sys.exit(f"mixed banding backends: {backs}")
    keys = [sid(s) for s in settings()]
    fmt = lambda v, p=4: "n/a" if v is None else f"{v:+.{p}f}"
    L = ["# Step 27 development (val chooses; train reported)", "", f"Banding backend: {next(iter(backs))} (undithered PQ "
         f"10-bit master). Val units {len(va)} ({sum(r['lossy'] for r in va)} lossy); train units {len(tr)}.", "",
         "## 8-bit sources (vs today = Step 15)", "", "| setting | val banding | val flat block grid | val PU -3 | val PU +3 | train banding |",
         "|---|---|---|---|---|---|"]
    tab = {}
    for k in keys:
        sv, st = _summ(va, k), _summ(tr, k)
        tab[k] = sv
        L.append(f"| {k} | {fmt(sv['band'])} | {fmt(sv['fbg'])} | {fmt(sv['pu_-3'], 3)} | {fmt(sv['pu_+3'], 3)} | {fmt(st['band'])} |")
    cand = [k for k in keys if _ok(tab[k])] or ["today"]
    pick = min(cand, key=lambda k: (round(tab[k]["band"], 6), weaker_key(k)))
    deep_rows = [r for r in va if "deep" in r]
    L += ["", "## 10-bit HEVC proxy (val lossy units re-encoded, decoded at 16 bits; vs no clean, today's path there)", "",
          "| setting | val banding | val flat block grid | val PU -3 | val PU +3 |", "|---|---|---|---|---|"]
    dtab = {}
    for k in keys:
        sv = _summ(deep_rows, k, part="deep", ref="raw")
        dtab[k] = sv
        L.append(f"| {k} | {fmt(sv['band'])} | {fmt(sv['fbg'])} | {fmt(sv['pu_-3'], 3)} | {fmt(sv['pu_+3'], 3)} |")
    scope = "all" if (_ok(dtab[pick]) and dtab[pick]["band"] < 0) else "8bit"
    st = next(s for s in settings() if sid(s) == pick)
    ch = {"tau_flat": st["tau_flat"], "frac": st["frac"], "scope": scope, "backend": va[0]["backend"],
          "table_8bit": tab, "table_deep": dtab, "date": time.strftime("%Y-%m-%d")}
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "choice.json").write_text(json.dumps(ch, indent=1), encoding="utf-8")
    L += ["", f"**Chosen: tau_flat = {st['tau_flat']:g}, frac = {st['frac']:g}, scope = {scope}** (lowest val banding "
              f"with val PU21 no more than 0.05 dB below today's; scope 'all' only if the same setting lowers banding on "
              f"the 10-bit proxy within that guard). The learned route: run `aces`, then `choose-aces`."]
    (OUT / "choose.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    return 0


# ================================================================================================ the learned route
_AP1_2020 = s10.AP1_2020.astype(np.float64)
ACES_NITS = 100.0   # ACEScg 1.0 shown as 100 nits for the PQ banding planes (the same in both arms; only differences count)


def read_exr(p: Path) -> np.ndarray:
    """An ACES master's RGB (float), with the OpenEXR module as tools/check_aces_masters.read_master reads them
    (OpenCV 5's EXR reader refuses them); OpenCV only if OpenEXR is missing."""
    try:
        import OpenEXR
    except ImportError:
        OpenEXR = None
    if OpenEXR is not None:
        with OpenEXR.File(str(p)) as f:
            ch = f.channels()
            if "RGB" in ch:
                rgb = np.asarray(ch["RGB"].pixels, np.float64)
            elif "RGBA" in ch:
                rgb = np.asarray(ch["RGBA"].pixels, np.float64)[..., :3]
            else:
                rgb = np.stack([np.asarray(ch[c].pixels, np.float64) for c in ("R", "G", "B")], axis=-1)
        return rgb
    import os
    os.environ.setdefault("OPENCV_IO_ENABLE_OPENEXR", "1")
    im = cv2.imread(str(p), cv2.IMREAD_UNCHANGED)
    if im is None:
        raise RuntimeError(f"cannot read {p} (no OpenEXR module, and OpenCV cannot read it)")
    return im[..., :3][..., ::-1].astype(np.float64)


def write_png16(p: Path, codes255: np.ndarray) -> None:
    v = np.clip(np.rint(np.asarray(codes255, np.float64) * (65535.0 / 255.0)), 0, 65535).astype(np.uint16)
    cv2.imwrite(str(p), v[..., ::-1])


def aces_run(cli: str, package: str, device: str, images: dict[str, np.ndarray]) -> dict[str, np.ndarray]:
    """images: name -> SDR codes (float 0..255) -> name -> the learned master in BT.2020 linear (ACEScg 1.0 = 1.0)."""
    out = {}
    with tempfile.TemporaryDirectory() as t:
        for name, codes in images.items():
            d_in, d_out = Path(t) / f"in_{name}", Path(t) / f"out_{name}"
            d_in.mkdir()
            write_png16(d_in / "frame.png", codes)
            r = subprocess.run([cli, "aces-v2", package, str(d_in / "frame.png"), "--out", str(d_out), "--device", device,
                                "--exr", "float", "--exr-gamut", "acescg"], capture_output=True, text=True)
            exrs = sorted(d_out.rglob("*.exr")) if d_out.exists() else []
            if r.returncode != 0 or not exrs:
                made = sorted(str(q.relative_to(d_out)) for q in d_out.rglob("*")) if d_out.exists() else []
                raise RuntimeError(f"aces-v2 failed for {name}: exit {r.returncode} (0x{r.returncode & 0xFFFFFFFF:08X}); "
                                   f"stderr: {r.stderr[-600:].strip() or '(none)'}; stdout: {r.stdout[-600:].strip() or '(none)'}; "
                                   f"files made: {made[:10] or 'none'}")
            out[name] = np.maximum(read_exr(exrs[0]) @ _AP1_2020.T, 0.0)
    return out


def aces_arms(cli, package, device, codes_native: np.ndarray, bits: int, lossy: bool, ch: dict) -> dict:
    """The learned master today (none), before (the SDR cleaned by the chosen setting) and after (each tau_pq)."""
    st_clean = fs.clean(codes_native, bits=bits, lossy=lossy, tau_flat=ch["tau_flat"], frac=ch["frac"], scope="all")
    ms = aces_run(cli, package, device, {"none": codes_native, "before": st_clean})
    arms = {"none": ms["none"], "before": ms["before"]}
    for t in TAU_PQ:
        nits = fs.master_after(ms["none"] * ACES_NITS, codes_native, t, ch["frac"]) / ACES_NITS
        arms[f"after{t:g}"] = nits
    return arms


def cmd_aces(a):
    ch = json.loads((OUT / "choice.json").read_text(encoding="utf-8"))
    which = ch["backend"]
    out = _out("aces_val", None)
    done = _done(out)
    units = []
    for src in sd.SOURCES:
        units += sd.rows_of(src, "val")
    units.sort(key=lambda u: zlib.crc32(str(u["unit"]).encode()))
    units = units[:a.cap] if a.cap else units
    with out.open("a", encoding="utf-8") as f:
        for u in units:
            if u["unit"] in done:
                continue
            s, h = u["frames"][len(u["frames"]) // 2]
            native = s15.read_native(s)
            fr = sd.read_frame(s, h, u["primaries"], DETAIL_W)
            row = {"unit": u["unit"], "source": u["source"], "backend": which}
            if native is None or fr is None:
                row["skipped"] = "unreadable"
                f.write(json.dumps(row) + "\n")
                continue
            codes_d, true = fr
            lossy = s15.unit_lossy(u)
            native_b = s15.at_width(native, BAND_W).astype(np.float64)
            arms = aces_arms(a.cli, a.package, a.device, native_b, 8, lossy, ch)
            planes = [cl.pq_luma10(arms[k] * ACES_NITS, False) for k in arms]
            flat = fs.flat_mask(native_b, ch["frac"])
            res = {}
            k0 = None
            for key, bval in zip(arms, band_planes(planes, which)):
                g = fs.flat_block_grid(fs.pq_y_float(arms[key] * ACES_NITS), flat)
                det = cv2.resize(arms[key].astype(np.float32), (codes_d.shape[1], codes_d.shape[0]),
                                 interpolation=cv2.INTER_AREA).astype(np.float64)
                if k0 is None:
                    k0 = s10.fit(det @ b9.W2020, true @ b9.W2020, codes_d.max(-1))
                res[key] = {"band": round(float(bval), 5), "fbg": None if g != g else round(g, 5)}
                if k0 is not None:
                    r = b9.score((det * k0) @ b9.W2020, true @ b9.W2020, codes_d.max(-1))
                    res[key].update({"pu_-3ev": r["pu_-3ev"], "pu_+3ev": r["pu_+3ev"]})
            row["res"] = res
            f.write(json.dumps(row) + "\n")
            f.flush()
            print(u["unit"], json.dumps({k: v["band"] for k, v in res.items()}), flush=True)
    return 0


def cmd_choose_aces(a):
    rows = [r for r in _rows("aces_val*.jsonl") if "res" in r]
    if not rows:
        sys.exit("run aces first")
    keys = list(rows[0]["res"])
    tab = {k: _summ(rows, k, ref="none") for k in keys}
    cand = [k for k in keys if k != "none" and _ok(tab[k]) and tab[k]["band"] < 0]
    order = {"none": 0, "before": 1}
    pick = min(cand, key=lambda k: (round(tab[k]["band"], 6), order.get(k, 2), k)) if cand else "none"
    ch = json.loads((OUT / "choice.json").read_text(encoding="utf-8"))
    ch["aces_placement"] = "none" if pick == "none" else ("before" if pick == "before" else "after")
    ch["tau_pq_flat"] = float(pick[5:]) if pick.startswith("after") else None
    ch["table_aces"] = tab
    (OUT / "choice.json").write_text(json.dumps(ch, indent=1), encoding="utf-8")
    fmt = lambda v, p=4: "n/a" if v is None else f"{v:+.{p}f}"
    L = ["", "## The learned ACES 2.0 route (val, vs its master today)", "", "| arm | banding | flat block grid | PU -3 | PU +3 |",
         "|---|---|---|---|---|"] + [f"| {k} | {fmt(t['band'])} | {fmt(t['fbg'])} | {fmt(t['pu_-3'], 3)} | {fmt(t['pu_+3'], 3)} |"
                                     for k, t in tab.items() if k != "none"]
    L += ["", f"**Learned route: {ch['aces_placement']}" + (f", tau_pq_flat = {ch['tau_pq_flat']:g}" if ch["tau_pq_flat"] else "") + "**"]
    with (OUT / "choose.md").open("a", encoding="utf-8") as f:
        f.write("\n".join(L) + "\n")
    print("\n".join(L))
    return 0


def cmd_freeze(a):
    ch = json.loads((OUT / "choice.json").read_text(encoding="utf-8"))
    if "aces_placement" not in ch and not a.no_aces:
        sys.exit("run choose-aces first, or freeze --no-aces to freeze the analytic part with the learned route 'none'")
    fz = {k: ch.get(k) for k in ("tau_flat", "frac", "scope", "backend")}
    fz["aces_placement"] = ch.get("aces_placement", "none")
    fz["tau_pq_flat"] = ch.get("tau_pq_flat")
    reg = json.loads(EXP.read_text(encoding="utf-8"))
    if reg.get("frozen_choice") and {k: reg["frozen_choice"].get(k) for k in fz} != fz:
        sys.exit("a different choice is already frozen: stop and look into it")
    reg.setdefault("frozen_choice", {**fz, "frozen": time.strftime("%Y-%m-%d"),
                                     "note": "chosen on val only, before any check-shot or Meridian scoring"})
    EXP.write_text(json.dumps(reg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print("frozen:", fz)
    return 0


def _frozen():
    fz = json.loads(EXP.read_text(encoding="utf-8")).get("frozen_choice")
    if not fz:
        sys.exit("no frozen choice: collect, choose, aces, choose-aces, review, freeze")
    if s15.backend() != fz["backend"]:
        sys.exit(f"this machine measures banding with {s15.backend()}, the study used {fz['backend']}")
    return fz


# ================================================================================================ gate
def probe(mv: Path) -> dict:
    r = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height,pix_fmt",
                        "-of", "json", str(mv)], capture_output=True, text=True, check=True)
    return json.loads(r.stdout)["streams"][0]


def app_bits(pix_fmt: str) -> int:
    """As the app: an 8-bit format decodes to 8-bit frames; anything deeper to 16-bit PNG frames."""
    deep = ("p9", "p10", "p12", "p14", "p16", "p010", "p016", "rgb48", "rgba64", "10le", "10be", "12le", "12be", "16le", "16be")
    return 16 if any(d in pix_fmt for d in deep) else 8


def app_frames(mv: Path, width: int, bits: int):
    """Every frame as the app's codes (float 0..255) at `width`: 8-bit sources as whole codes, deep ones from rgb48."""
    p0 = probe(mv)
    w0, h0 = int(p0["width"]), int(p0["height"])
    h = max(2, int(round(h0 * width / w0)) // 2 * 2)
    pf, dt, scale = ("rgb24", np.uint8, 1.0) if bits == 8 else ("rgb48le", np.uint16, 255.0 / 65535.0)
    p = subprocess.Popen(["ffmpeg", "-v", "error", "-i", str(mv), "-vf", f"scale={width}:{h}:flags=area,format={pf}",
                          "-f", "rawvideo", "-pix_fmt", pf, "-"], stdout=subprocess.PIPE)
    n = width * h * 3 * np.dtype(dt).itemsize
    while True:
        b = p.stdout.read(n)
        if len(b) < n:
            break
        yield np.frombuffer(b, dt).reshape(h, width, 3).astype(np.float64) * scale
    p.wait()


def today_clean(codes, bits, qp_frame, temporal):
    """The shipping path (Step 15): on an 8-bit source deblock + deband 1.5 + temporal; deeper sources untouched."""
    if bits != 8:
        return codes
    return cl.clean(qp_frame, lossy=True, tau=fs.TAU, scope="all8bit", temporal=temporal)


def chosen_clean(codes, bits, qp_frame, temporal, fz):
    src = qp_frame if bits == 8 else codes
    return fs.clean(src, bits=bits, lossy=True, tau_flat=fz["tau_flat"], frac=fz["frac"], scope=fz["scope"], temporal=temporal)


def gate_shot(mv: Path, fz, which, aces=None):
    import step10_flicker as fl
    bits = app_bits(probe(mv)["pix_fmt"])
    qp = s15.movie_auto_qp(mv) if bits == 8 else 0       # the app's Clean compression probe (8-bit only, as Step 15)
    frames = app_frames(mv, BAND_W, bits)
    deblocked = s15.movie_frames(mv, BAND_W, qp) if qp > 0 else None
    t_today, t_clean = cl.Temporal(0.5), cl.Temporal(0.5)
    m_today, m_clean = fl.Meter(), fl.Meter()
    pt, pc, pdt, pdc, gt, gc, flat_share = [], [], [], [], [], [], []
    a_rows = []
    off_identical, i = True, 0
    for fr in frames:
        qf = next(deblocked).astype(np.float64) if deblocked is not None else fr
        a = today_clean(fr, bits, qf, t_today)
        b = chosen_clean(fr, bits, qf, t_clean, fz)
        ma, mb = master(a), master(b)
        c8 = np.clip(np.rint(fr), 0, 255).astype(np.uint8)
        m_today.add(c8, ma)
        m_clean.add(c8, mb)
        if i % 8 == 0:
            flat = fs.flat_mask(fr, fz["frac"])
            flat_share.append(float((flat > 0.5).mean()))
            pt.append(cl.pq_luma10(ma, False)); pc.append(cl.pq_luma10(mb, False))
            pdt.append(cl.pq_luma10(ma, True, frame=i)); pdc.append(cl.pq_luma10(mb, True, frame=i))
            gt.append(fs.flat_block_grid(fs.pq_y_float(ma), flat)); gc.append(fs.flat_block_grid(fs.pq_y_float(mb), flat))
            if True:   # (5): the setting at Step 15's values is today's path, bit for bit
                off = fs.clean(fr if bits != 8 else qf, bits=bits, lossy=True, tau_flat=fs.TAU, frac=fz["frac"], scope="8bit",
                               temporal=None)
                ref = fr if bits != 8 else cl.clean(qf, lossy=True, tau=fs.TAU, scope="all8bit")
                off_identical &= bool(np.array_equal(off, ref))
            if aces is not None and fz.get("aces_placement", "none") != "none" and i % 24 == 0:
                arms = aces_arms(aces["cli"], aces["package"], aces["device"], fr, bits, True, fz)
                key = "before" if fz["aces_placement"] == "before" else f"after{fz['tau_pq_flat']:g}"
                for nm, arr in (("none", arms["none"]), ("chosen", arms[key])):
                    a_rows.append((nm, cl.pq_luma10(arr * ACES_NITS, False), fs.flat_block_grid(fs.pq_y_float(arr * ACES_NITS), flat)))
        i += 1
    bt, bc = band_planes(pt, which), band_planes(pc, which)
    bdt, bdc = band_planes(pdt, which), band_planes(pdc, which)
    nanmean = lambda v: float(np.nanmean(v)) if np.isfinite(v).any() else None
    row = {"shot": mv.name, "bits": bits, "qp": qp, "band_today": float(np.mean(bt)), "band_clean": float(np.mean(bc)),
           "band_dith_today": float(np.mean(bdt)), "band_dith_clean": float(np.mean(bdc)),
           "fbg_today": nanmean(np.array(gt, float)), "fbg_clean": nanmean(np.array(gc, float)),
           "flat_share": float(np.mean(flat_share)), "t_today": m_today.p95()[0], "t_clean": m_clean.p95()[0],
           "off_identical": off_identical}
    if a_rows:
        an = [r for r in a_rows if r[0] == "none"]; ac = [r for r in a_rows if r[0] == "chosen"]
        row["aces"] = {"band_today": float(np.mean(band_planes([r[1] for r in an], which))),
                       "band_clean": float(np.mean(band_planes([r[1] for r in ac], which))),
                       "fbg_today": nanmean(np.array([r[2] for r in an], float)),
                       "fbg_clean": nanmean(np.array([r[2] for r in ac], float))}
    return row


def cmd_gate(a):
    fz = _frozen()
    which = fz["backend"]
    aces = {"cli": a.cli, "package": a.package, "device": a.device} if a.cli and a.package else None
    if fz.get("aces_placement", "none") != "none" and aces is None:
        sys.exit("the frozen choice has a learned-route placement: pass --cli and --package")
    reg10 = json.loads((REPO / "configs" / "experiments" / "step10_time_aware_residual_1_5.json").read_text(encoding="utf-8"))
    frozen = {r["shot"]: r["sha256"] for r in reg10["baselines_measured"]["check_shots"]["shots"]}
    res = {"choice": fz, "backend": which, "check_shots": [], "reported": []}
    for name in sorted(frozen):
        mv = Path(a.video) / name
        if hashlib.sha256(mv.read_bytes()).hexdigest() != frozen[name]:
            sys.exit(f"{name} is not the frozen check shot")
        res["check_shots"].append(gate_shot(mv, fz, which, aces))
        print(json.dumps(res["check_shots"][-1]), flush=True)
    extra = Path(a.extra)
    if extra.is_file():
        res["reported"].append(gate_shot(extra, fz, which, aces))
    # detail on the frozen frames (Meridian): as the app runs them (8-bit PNG) and through a forced 10-bit HEVC re-encode
    items = [it for it in json.loads((REPO / "configs" / "compare_set_step10.json").read_text(encoding="utf-8"))["items"]
             if it["kind"] in ("meridian", "moves")]
    det = []
    for it in items:
        fr = sd.read_frame(it["sdr_path"], it["hdr_path"], "2020" if it["kind"] == "meridian" else "709", DETAIL_W)
        native = s15.read_native(it["sdr_path"])
        if fr is None or native is None:
            continue
        codes, true = fr
        c8 = np.rint(codes * 255.0)
        today = master(cl.clean(c8, lossy=False, tau=fs.TAU, scope="all8bit", width_for_radius=DETAIL_W))
        k = s10.fit(today @ b9.W2020, true @ b9.W2020, codes.max(-1))
        if k is None:
            continue
        m = codes.max(-1)
        sc = lambda x: {mm: v for mm, v in b9.score((x * k) @ b9.W2020, true @ b9.W2020, m).items() if mm in ("pu_-3ev", "pu_+3ev")}
        row = {"kind": it["kind"], "shot": it["shot"], "today": sc(today)}
        row["app"] = sc(master(fs.clean(c8, bits=8, lossy=False, tau_flat=fz["tau_flat"], frac=fz["frac"], scope=fz["scope"],
                                        width_for_radius=DETAIL_W)))
        deep = at_width_f(x265_10bit(native, 0.10), DETAIL_W)
        if deep.shape[:2] == c8.shape[:2]:
            row["deep_today"] = sc(master(deep))
            row["deep"] = sc(master(fs.clean(deep, bits=16, lossy=True, tau_flat=fz["tau_flat"], frac=fz["frac"],
                                             scope=fz["scope"], width_for_radius=DETAIL_W)))
        if aces is not None and fz.get("aces_placement", "none") != "none":
            nat = s15.at_width(native, DETAIL_W).astype(np.float64)
            if nat.shape[:2] == c8.shape[:2]:
                arms = aces_arms(aces["cli"], aces["package"], aces["device"], nat, 8, False, fz)
                key = "before" if fz["aces_placement"] == "before" else f"after{fz['tau_pq_flat']:g}"
                ka = s10.fit(arms["none"] @ b9.W2020, true @ b9.W2020, m)
                if ka is not None:
                    sa = lambda x: {mm: v for mm, v in b9.score((x * ka) @ b9.W2020, true @ b9.W2020, m).items() if mm in ("pu_-3ev", "pu_+3ev")}
                    row["aces_today"], row["aces"] = sa(arms["none"]), sa(arms[key])
        det.append(row)
    res["detail"] = det
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "gate.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    print(f"gate measured: {len(res['check_shots'])} shots, {len(det)} frozen frames")
    return 0


def cmd_report(a):
    res = json.loads((OUT / "gate.json").read_text(encoding="utf-8"))
    fz, sh = res["choice"], res["check_shots"]
    boot = lambda d: s10.cluster_bootstrap(d, seed=SEED)
    b1 = boot({s["shot"]: [s["band_clean"] - s["band_today"]] for s in sh})
    s07 = next((s for s in sh if s["shot"] == "07V.mp4"), None)
    p2 = bool(s07 and s07["band_clean"] < s07["band_today"] and s07["fbg_clean"] is not None and s07["fbg_today"] is not None
              and s07["fbg_clean"] < s07["fbg_today"])
    det = {}
    for pair in (("app", "today"), ("deep", "deep_today"), ("aces", "aces_today")):
        for mm in ("pu_-3ev", "pu_+3ev"):
            dd = defaultdict(list)
            for r in res["detail"]:
                if r["kind"] == "meridian" and pair[0] in r and pair[1] in r:
                    dd[r["shot"]].append(r[pair[0]][mm] - r[pair[1]][mm])
            if dd:
                det[f"{pair[0]}/{mm}"] = boot(dd)
    flick = all(s["t_clean"] is None or (s["t_today"] is not None and s["t_clean"] <= s["t_today"] + 0.01) for s in sh)
    off = all(s["off_identical"] for s in sh)
    parts = [b1[2] < 0, p2, all(v[1] > -0.1 for v in det.values()) and bool(det), flick, off]
    if fz.get("aces_placement", "none") != "none":
        ab = boot({s["shot"]: [s["aces"]["band_clean"] - s["aces"]["band_today"]] for s in sh if "aces" in s})
        a07 = (s07 or {}).get("aces") or {}
        parts += [ab[2] < 0, bool(a07) and a07["band_clean"] < a07["band_today"] and (a07.get("fbg_clean") or 9) < (a07.get("fbg_today") or 0)]
    f4 = lambda t: f"{t[0]:+.4f} [{t[1]:+.4f}, {t[2]:+.4f}]"
    r3 = lambda v: "n/a" if v is None else f"{v:.3f}"
    L = ["# Step 27 gate", "", f"Frozen: tau_flat {fz['tau_flat']:g}, frac {fz['frac']:g}, scope {fz['scope']}, learned route "
         f"{fz.get('aces_placement', 'none')}; banding backend {res['backend']} (undithered).", "",
         "| part | result | needs |", "|---|---|---|",
         f"| (1) banding, ten check shots (chosen minus today) | {f4(b1)} | upper end < 0 |",
         f"| (2) 07V: banding and flat block grid lower | {s07 and r3(s07['band_today'])}->{s07 and r3(s07['band_clean'])}, "
         f"{s07 and r3(s07['fbg_today'])}->{s07 and r3(s07['fbg_clean'])} | both lower |"]
    L += [f"| (3) detail {k} | {f4(v)} | lower end > -0.1 |" for k, v in det.items()]
    L += ["| (4) flicker | " + ", ".join(f"{s['shot']} {r3(s['t_today'])}->{r3(s['t_clean'])}" for s in sh) + " | +0.01 at most |",
          f"| (5) off = today, bit for bit | {off} | true |", "| (6) same output | deterministic code; tests | true |", "",
          "Per shot (bits, flat share, banding today->chosen, dithered today->chosen):", ""]
    L += [f"- {s['shot']}: {s['bits']}-bit, flat {s['flat_share']:.2f}, {s['band_today']:.3f}->{s['band_clean']:.3f}, "
          f"dithered {s['band_dith_today']:.4f}->{s['band_dith_clean']:.4f}" for s in sh + res.get("reported", [])]
    L += ["", f"**Gate: {'passes' if all(parts) else 'does not pass'}.**"]
    (OUT / "gate.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    if a.write_registration:
        reg = json.loads(EXP.read_text(encoding="utf-8"))
        reg[f"result_{time.strftime('%Y_%m_%d')}"] = {"tool": "tools/step27_study.py report", "gate_pass": all(parts),
                                                      "banding_check_shots": b1, "shot_07V": s07, "detail": det,
                                                      "flicker_ok": flick, "off_identical": off}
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
    sub.add_parser("choose")
    ac = sub.add_parser("aces"); ac.add_argument("--cli", required=True); ac.add_argument("--package", required=True)
    ac.add_argument("--device", default="cuda"); ac.add_argument("--cap", type=int, default=60)
    sub.add_parser("choose-aces")
    fz = sub.add_parser("freeze"); fz.add_argument("--no-aces", action="store_true")
    g = sub.add_parser("gate"); g.add_argument("--video", default="D:\\video"); g.add_argument("--extra", default="D:\\v02\\04.mp4")
    g.add_argument("--cli"); g.add_argument("--package"); g.add_argument("--device", default="cuda")
    r = sub.add_parser("report"); r.add_argument("--write-registration", action="store_true")
    a = ap.parse_args(argv)
    sd.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    s10.MAPS[:] = sd.MAPS
    sd.CORPUS = a.corpus
    return {"backend": s15.cmd_backend, "collect": cmd_collect, "choose": cmd_choose, "aces": cmd_aces,
            "choose-aces": cmd_choose_aces, "freeze": cmd_freeze, "gate": cmd_gate, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
