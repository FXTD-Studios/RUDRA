#!/usr/bin/env python3
"""1.5 Step 28: frame stacking, the study and the gate (configs/experiments/step28_frame_stacking_1_5.json).

    python tools/step28_study.py collect --split val [--shard 0/8]     # camera-move val clips: today vs the grid
    python tools/step28_study.py choose                                # K, sigma -> reports/step28/choose.md
    python tools/step28_study.py freeze
    python tools/step28_study.py gate --video D:\\video [--shard 0/8]  # camera-move test clips + the ten check shots
    python tools/step28_study.py report [--write-registration]

Every frame of a clip is used in order. The reference is a float SDR made from the clip's HDR truth; the variants
are that reference rounded and encoded as sources reach the app (8-bit and 10-bit, lossless and lossy).
"""
from __future__ import annotations

import argparse
import hashlib
import json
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
import step27_study as s27  # noqa: E402
import step28_stack as st  # noqa: E402

EXP = REPO / "configs" / "experiments" / "step28_frame_stacking_1_5.json"
OUT = REPO / "reports" / "step28"
W = 960
GRID = [(2, 0.75), (2, 1.5), (4, 0.75), (4, 1.5)]
VARIANTS = (("png8", 8, None), ("png10", 10, None), ("x264_8bit", 8, 0.12), ("x265_10bit_005", 10, 0.05),
            ("x265_10bit_012", 10, 0.12))
SEED = 20261211
M2020_709 = np.linalg.inv(s10.M709_2020.astype(np.float64))


def sid(K, s) -> str:
    return f"K{K}_s{s:g}"


def master(codes255):
    return s15.master(codes255)


# ================================================================================================ data
def clip_reference(u):
    """The clip's frames as (reference SDR float codes 0..255 at W, truth BT.2020 nits at W), and the corpus SDR codes."""
    frames = s15._all_frames(u)
    got = [sd.read_frame(s, h, "709", W) for s, h in frames]
    got = [g for g in got if g is not None and g[1] is not None]
    if len(got) < 5:
        return None
    mid = got[len(got) // 2]
    t709 = mid[1] @ M2020_709.T
    y_true = (t709 @ np.array([0.2126, 0.7152, 0.0722])) / 203.0
    y_sdr = (np.power(mid[0], 2.4) @ np.array([0.2126, 0.7152, 0.0722]))
    sel = (mid[0].max(-1) > 0.15) & (mid[0].max(-1) < 0.8) & (y_true > 0) & (y_sdr > 0)
    gain = float(np.median(y_true[sel] / y_sdr[sel])) if sel.sum() > 100 else 1.0
    refs, truths = [], []
    for codes, true2020 in got:
        lin = np.maximum(true2020 @ M2020_709.T, 0.0) / 203.0 / gain
        refs.append(np.clip(lin, 0.0, 1.0) ** (1 / 2.4) * 255.0)
        truths.append(true2020)
    return refs, truths


def _ffmpeg_roundtrip(frames_rgb, pix_in, dtype, enc_args, pix_out_fmt, dec_fmt, out_dtype):
    h, w = frames_rgb[0].shape[:2]
    with tempfile.TemporaryDirectory() as t:
        raw = Path(t) / "in.raw"
        raw.write_bytes(b"".join(np.ascontiguousarray(f, dtype).tobytes() for f in frames_rgb))
        enc = Path(t) / "o.mkv"
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", pix_in, "-s", f"{w}x{h}", "-r", "24",
                        "-i", str(raw)] + enc_args + ["-pix_fmt", pix_out_fmt, str(enc)], check=True)
        out = subprocess.run(["ffmpeg", "-v", "error", "-i", str(enc), "-f", "rawvideo", "-pix_fmt", dec_fmt, "-"],
                             capture_output=True, check=True).stdout
    return [a.astype(np.float64) for a in np.frombuffer(out, out_dtype).reshape(-1, h, w, 3)]


def make_variant(refs, name, bits, bpp):
    """The reference sequence as a source reaches the app, decoded as the app decodes it (float codes 0..255)."""
    if name == "png8":
        return [np.rint(r) for r in refs]
    if name == "png10":
        return [np.rint(r * 1023.0 / 255.0) * 255.0 / 1023.0 for r in refs]
    h, w = refs[0].shape[:2]
    kbps = str(max(50, int(round(bpp * w * h * 24 / 1000.0)))) + "k"
    if bits == 8:
        return _ffmpeg_roundtrip([np.clip(np.rint(r), 0, 255) for r in refs], "rgb24", np.uint8,
                                 ["-c:v", "libx264", "-preset", "medium", "-b:v", kbps], "yuv420p", "rgb24", np.uint8)
    dec = _ffmpeg_roundtrip([np.clip(np.rint(r * 257.0), 0, 65535) for r in refs], "rgb48le", "<u2",
                            ["-c:v", "libx265", "-x265-params", "log-level=error", "-b:v", kbps], "yuv420p10le",
                            "rgb48le", "<u2")
    return [d * (255.0 / 65535.0) for d in dec]


def lossy(name) -> bool:
    return name.startswith("x26")


# ================================================================================================ arms
def run_arms(dec, bits, is_lossy, settings, refs=None, truths=None):
    """today and each setting over the whole sequence. Returns per arm: outputs' metrics against refs (if given),
    the PU21 on the middle frame, flicker, round trip; and the common motion mask per frame (K=2's)."""
    n = len(dec)
    qp = cl.auto_qp([np.clip(np.rint(d), 0, 255).astype(np.uint8) for d in dec[:: max(1, n // 5)][:5]]) if (bits == 8 and is_lossy) else 0
    base = [cl.spp(np.clip(np.rint(d), 0, 255).astype(np.uint8), qp).astype(np.float64) if qp > 0 else d for d in dec]
    flow, lumas, cache = st.Flow(), [None] * n, {}
    arms = {"today": None}
    arms.update({sid(K, s): (K, s) for K, s in settings})
    out = {}
    motion = []
    for t in range(n):
        info = {}
        st.stack(base, t, 2, 1.5, bits, flow, lumas, info, cache)
        motion.append(info["motion"])
    for name, ks in arms.items():
        temporal = cl.Temporal(0.5) if (bits == 8 and is_lossy and ks is None) else None
        meter = __import__("step10_flicker").Meter()
        se_all = se_mot = n_all = n_mot = 0.0
        rt = []
        mid_master = None
        for t in range(n):
            y = base[t] if ks is None else st.stack(base, t, ks[0], ks[1], bits, flow, lumas, None, cache)
            if ks is not None:
                rt.append(st.round_trip_share(y, base[t], bits))
            if bits == 8:
                y = cl.clean(y, lossy=is_lossy, tau=1.5, scope="all8bit", temporal=temporal)
            m = master(y)
            meter.add(np.clip(np.rint(dec[t]), 0, 255).astype(np.uint8), m)
            if refs is not None:
                d2 = ((y - refs[t]) ** 2)[8:-8, 8:-8].mean(axis=2)
                mo = motion[t][8:-8, 8:-8]
                se_all += d2.sum(); n_all += d2.size
                se_mot += d2[mo].sum(); n_mot += mo.sum()
            if t == n // 2:
                mid_master = m
        row = {"flicker": meter.p95()[0], "round_trip": float(np.min(rt)) if rt else 1.0}
        if refs is not None:
            row["rms"] = float(np.sqrt(se_all / max(n_all, 1)))
            row["rms_motion"] = float(np.sqrt(se_mot / n_mot)) if n_mot > 100 else None
        if truths is not None:
            row["_mid"] = mid_master
        out[name] = row
    if truths is not None:
        true = truths[n // 2]
        cm = (dec[n // 2] / 255.0).max(-1)
        k = s10.fit(out["today"]["_mid"] @ b9.W2020, true @ b9.W2020, cm)
        for name in out:
            mm = out[name].pop("_mid")
            if k is not None:
                r = b9.score((mm * k) @ b9.W2020, true @ b9.W2020, cm)
                out[name].update({"pu_-3ev": r["pu_-3ev"], "pu_+3ev": r["pu_+3ev"]})
    return out, qp


def _clips(split, shard):
    us = sd.rows_of("moves", split)
    if shard:
        us = [u for u in us if zlib.crc32(str(u["unit"]).encode()) % shard[1] == shard[0]]
    return us


def _out(name, shard):
    OUT.mkdir(parents=True, exist_ok=True)
    return OUT / (f"{name}.jsonl" if shard is None else f"{name}_s{shard[0]}of{shard[1]}.jsonl")


def _done(p):
    return {json.loads(l)["unit"] for l in p.read_text(encoding="utf-8").splitlines() if l.strip()} if p.exists() else set()


def collect_clips(split, shard, settings, outname):
    out = _out(outname, shard)
    done = _done(out)
    n = 0
    with out.open("a", encoding="utf-8") as f:
        for u in _clips(split, shard):
            if u["unit"] in done:
                continue
            t0 = time.time()
            got = clip_reference(u)
            row = {"unit": u["unit"], "split": split}
            if got is None:
                row["skipped"] = "too few readable frames"
            else:
                refs, truths = got
                row["frames"] = len(refs)
                row["variants"] = {}
                for name, bits, bpp in VARIANTS:
                    dec = make_variant(refs, name, bits, bpp)
                    res, qp = run_arms(dec, bits, lossy(name), settings, refs, truths)
                    row["variants"][name] = {"bits": bits, "qp": qp, "arms": res}
                row["seconds"] = round(time.time() - t0, 1)
            f.write(json.dumps(row) + "\n")
            f.flush()
            n += 1
            print(u["unit"], row.get("seconds"), flush=True)
    print(f"{outname}{'' if not shard else f' shard {shard[0]}/{shard[1]}'}: {n} clips this run", flush=True)


def cmd_collect(a):
    if a.split != "val":
        sys.exit("collect reads the val split only (test is the gate's)")
    collect_clips("val", sd._shard_of(a), GRID, "collect_val")
    return 0


def _rows(pattern):
    last = {}
    for p in sorted(OUT.glob(pattern)):
        for l in p.read_text(encoding="utf-8").splitlines():
            if l.strip():
                r = json.loads(l)
                last[r["unit"]] = r
    return [r for r in last.values() if "variants" in r]


def _summ(rows, key, only=None):
    """Means over clips of (setting minus today) per measure, each clip the mean over its variants."""
    out = defaultdict(list)
    for r in rows:
        per = defaultdict(list)
        for vn, v in r["variants"].items():
            if only and not only(vn, v):
                continue
            a, t = v["arms"][key], v["arms"]["today"]
            for m in ("rms", "rms_motion", "pu_-3ev", "pu_+3ev", "flicker"):
                if a.get(m) is not None and t.get(m) is not None:
                    per[m].append(a[m] - t[m])
        for m, vals in per.items():
            out[m].append(float(np.mean(vals)))
    return {m: float(np.mean(v)) for m, v in out.items()} | {"n": len(rows)}


def cmd_choose(a):
    rows = _rows("collect_val*.jsonl")
    if not rows:
        sys.exit("collect val first")
    tab = {sid(K, s): _summ(rows, sid(K, s)) for K, s in GRID}
    ok = lambda t: (t.get("rms_motion", 0) <= 0.02 and t.get("pu_-3ev", 0) >= -0.05 and t.get("pu_+3ev", 0) >= -0.05
                    and t.get("flicker", 0) <= 0.005)
    cand = [k for k in tab if ok(tab[k])]
    pick = min(cand, key=lambda k: (round(tab[k]["rms"], 4), int(k[1:k.index("_")]), float(k.split("_s")[1]))) if cand else None
    f = lambda v, p=4: "n/a" if v is None else f"{v:+.{p}f}"
    L = ["# Step 28 development (camera-move val clips)", "", f"{len(rows)} clips, every frame; variants: "
         + ", ".join(v[0] for v in VARIANTS) + ".", "", "## Setting minus today (mean over clips)", "",
         "| setting | RMS all | RMS motion | PU -3 | PU +3 | flicker |", "|---|---|---|---|---|---|"]
    L += [f"| {k} | {f(t.get('rms'))} | {f(t.get('rms_motion'))} | {f(t.get('pu_-3ev'), 3)} | {f(t.get('pu_+3ev'), 3)} | {f(t.get('flicker'))} |"
          for k, t in tab.items()]
    L += ["", "## Per variant (RMS all, setting minus today)", "", "| variant | " + " | ".join(tab) + " |", "|---|" + "---|" * len(tab)]
    for vn, _, _ in VARIANTS:
        L.append(f"| {vn} | " + " | ".join(f(_summ(rows, k, lambda n, v: n == vn).get("rms")) for k in tab) + " |")
    today_rms = {vn: float(np.mean([r["variants"][vn]["arms"]["today"]["rms"] for r in rows if vn in r["variants"]])) for vn, _, _ in VARIANTS}
    L += ["", "Today's RMS against the reference, per variant: " + ", ".join(f"{k} {v:.3f}" for k, v in today_rms.items()) + " codes."]
    ch = {"K": None, "sigma": None, "table": tab, "date": time.strftime("%Y-%m-%d")}
    if pick:
        K, s = int(pick[1:pick.index("_")]), float(pick.split("_s")[1])
        ch.update(K=K, sigma=s)
        L += ["", f"**Chosen: K = {K}, sigma = {s:g}** (lowest RMS within the motion, detail and flicker guards)."]
    else:
        L += ["", "**No setting passes the guards: stacking is not chosen; the gate is not run (1.5 keeps today's path).**"]
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "choice.json").write_text(json.dumps(ch, indent=1), encoding="utf-8")
    (OUT / "choose.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    return 0


def cmd_freeze(a):
    ch = json.loads((OUT / "choice.json").read_text(encoding="utf-8"))
    if ch.get("K") is None:
        sys.exit("nothing chosen: no freeze")
    reg = json.loads(EXP.read_text(encoding="utf-8"))
    fz = {"K": ch["K"], "sigma": ch["sigma"]}
    if reg.get("frozen_choice") and {k: reg["frozen_choice"][k] for k in fz} != fz:
        sys.exit("a different choice is already frozen")
    reg.setdefault("frozen_choice", {**fz, "frozen": time.strftime("%Y-%m-%d"), "note": "chosen on val only"})
    EXP.write_text(json.dumps(reg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print("frozen:", fz)
    return 0


# ================================================================================================ gate
def check_shot(mv: Path, fz):
    """A check shot at its own size, through a sliding window: flicker (960 wide) today vs stacked, the round trip,
    and for 07V a review sheet at -3 EV."""
    import step10_flicker as fl
    bits_app = s27.app_bits(s27.probe(mv)["pix_fmt"])
    pf = s27.probe(mv)["pix_fmt"]
    bits_src = 8 if bits_app == 8 else (12 if "12" in pf else 10)
    w0 = int(s27.probe(mv)["width"])
    K, sg = fz["K"], fz["sigma"]
    window, idx = [], []
    flow, cache = st.Flow(), {}
    m_t, m_c = fl.Meter(), fl.Meter()
    rts, changed, t_out = [], [], 0
    temporal = cl.Temporal(0.5) if bits_app == 8 else None
    frames = s27.app_frames(mv, w0, bits_app)
    sheet = None

    def process(t_local, absolute):
        x = window[t_local]
        lumas = [None] * len(window)
        local_cache = {}
        y = st.stack(window, t_local, K, sg, bits_src, flow, lumas, None, local_cache)
        rts.append(st.round_trip_share(y, x, bits_src))
        changed.append(float(np.abs(y - x).mean()))
        a, b = x, y
        if bits_app == 8:
            a = cl.clean(a, lossy=True, tau=1.5, scope="all8bit", temporal=temporal)
            b = cl.clean(b, lossy=True, tau=1.5, scope="all8bit")
        small = lambda v: cv2.resize(v.astype(np.float32), (W, int(round(v.shape[0] * W / v.shape[1]))), interpolation=cv2.INTER_AREA).astype(np.float64)
        c8 = np.clip(np.rint(small(x)), 0, 255).astype(np.uint8)
        m_t.add(c8, master(small(a)))
        m_c.add(c8, master(small(b)))
        return a, b

    total = 0
    for fr in frames:
        window.append(fr)
        idx.append(total)
        total += 1
        if len(window) > 2 * K + 1:
            window.pop(0); idx.pop(0)
        centre = len(window) - 1 - K
        if centre >= 0 and idx[centre] == t_out:
            a, b = process(centre, t_out)
            if mv.name == "07V.mp4" and t_out == 48:
                sheet = (a, b)
            t_out += 1
    while t_out < total:          # the last K frames: fewer neighbours after them
        centre = idx.index(t_out)
        a, b = process(centre, t_out)
        if mv.name == "07V.mp4" and t_out == 48:
            sheet = (a, b)
        t_out += 1
    if sheet is not None:
        OUT.mkdir(parents=True, exist_ok=True)
        rows = []
        for lab, v in (("today", sheet[0]), ("stacked", sheet[1])):
            nits = master(v)
            vv = np.clip(nits / 8 / 203.0, 0, 1) ** (1 / 2.4) @ b9.W2020
            r = vv - cv2.GaussianBlur(vv, (0, 0), 24)
            g = (np.clip(0.5 + r * 40, 0, 1) * 255).astype(np.uint8)[: g_h(v)]
            g = cv2.cvtColor(g, cv2.COLOR_GRAY2BGR)
            cv2.putText(g, f"07V -3 EV, residual x40: {lab}", (20, 50), 0, 1.4, (0, 255, 255), 3)
            rows.append(g)
        cv2.imwrite(str(OUT / "07V_review.png"), np.vstack(rows))
    return {"shot": mv.name, "bits": bits_src, "t_today": m_t.p95()[0], "t_stacked": m_c.p95()[0],
            "round_trip": float(min(rts)), "mean_change_codes": float(np.mean(changed)), "frames": total}


def g_h(v):
    return int(v.shape[0] * 0.55)


def cmd_gate(a):
    fz = json.loads(EXP.read_text(encoding="utf-8")).get("frozen_choice")
    if not fz:
        sys.exit("no frozen choice")
    shard = sd._shard_of(a)
    if not a.shots_only:
        collect_clips("test", shard, [(fz["K"], fz["sigma"])], "gate_test")
    if shard is None or shard[0] == 0:
        reg10 = json.loads((REPO / "configs" / "experiments" / "step10_time_aware_residual_1_5.json").read_text(encoding="utf-8"))
        frozen = {r["shot"]: r["sha256"] for r in reg10["baselines_measured"]["check_shots"]["shots"]}
        res = []
        for name in sorted(frozen):
            mv = Path(a.video) / name
            if hashlib.sha256(mv.read_bytes()).hexdigest() != frozen[name]:
                sys.exit(f"{name} is not the frozen check shot")
            res.append(check_shot(mv, fz))
            print(json.dumps(res[-1]), flush=True)
        (OUT / "gate_shots.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    return 0


def cmd_report(a):
    fz = json.loads(EXP.read_text(encoding="utf-8"))["frozen_choice"]
    key = sid(fz["K"], fz["sigma"])
    rows = _rows("gate_test*.jsonl")
    shots = json.loads((OUT / "gate_shots.json").read_text(encoding="utf-8"))
    boot = lambda d: s10.cluster_bootstrap(d, seed=SEED)

    def per_clip(m, only=None):
        d = {}
        for r in rows:
            vals = [v["arms"][key][m] - v["arms"]["today"][m] for vn, v in r["variants"].items()
                    if (only is None or only(vn, v)) and v["arms"][key].get(m) is not None and v["arms"]["today"].get(m) is not None]
            if vals:
                d[r["unit"]] = [float(np.mean(vals))]
        return boot(d) if d else (float("nan"),) * 3
    p1 = per_clip("rms")
    p2 = per_clip("rms", lambda vn, v: v["bits"] == 10)
    p3 = per_clip("rms_motion")
    p4m, p4p = per_clip("pu_-3ev"), per_clip("pu_+3ev")
    flick = all(s["t_stacked"] is None or (s["t_today"] is not None and s["t_stacked"] <= s["t_today"] + 0.01) for s in shots)
    rt = all(s["round_trip"] == 1.0 for s in shots)
    parts = [p1[2] < 0, p2[2] < 0, p3[2] <= 0.02, p4m[1] > -0.1 and p4p[1] > -0.1, flick and rt]
    f4 = lambda t: f"{t[0]:+.4f} [{t[1]:+.4f}, {t[2]:+.4f}]"
    L = ["# Step 28 gate", "", f"Frozen: K = {fz['K']}, sigma = {fz['sigma']:g}. {len(rows)} camera-move test clips.", "",
         "| part | result | needs |", "|---|---|---|",
         f"| (1) RMS vs reference, all variants (stacked minus today) | {f4(p1)} | upper < 0 |",
         f"| (2) RMS, 10-bit variants | {f4(p2)} | upper < 0 |",
         f"| (3) RMS on motion pixels | {f4(p3)} | upper <= +0.02 |",
         f"| (4) PU21 -3 EV / +3 EV | {f4(p4m)} / {f4(p4p)} | lower > -0.1 |",
         "| (5) check shots: flicker, round trip | " + ", ".join(f"{s['shot']} {s['t_today']}->{s['t_stacked']} rt {s['round_trip']:.4f}" for s in shots) + " | +0.01 at most; 1.0 |",
         "| (6) off = today | by construction (K = 0 returns the frame) and tests | true |",
         "| (7) same output | deterministic (one thread); tests | true |", "",
         "Mean change per check shot (codes): " + ", ".join(f"{s['shot']} {s['mean_change_codes']:.4f}" for s in shots) + ".",
         "", "Review sheet: reports/step28/07V_review.png.", "", f"**Gate: {'passes' if all(parts) else 'does not pass'}.**"]
    (OUT / "gate.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    if a.write_registration:
        reg = json.loads(EXP.read_text(encoding="utf-8"))
        reg[f"result_{time.strftime('%Y_%m_%d')}"] = {"gate_pass": all(parts), "rms": p1, "rms_10bit": p2, "rms_motion": p3,
                                                      "pu": [p4m, p4p], "check_shots": shots}
        EXP.write_text(json.dumps(reg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--path-map", action="append", default=[])
    ap.add_argument("--corpus", default=sd.CORPUS)
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("collect"); c.add_argument("--split", default="val"); c.add_argument("--shard")
    sub.add_parser("choose"); sub.add_parser("freeze")
    g = sub.add_parser("gate"); g.add_argument("--video", default="D:\\video"); g.add_argument("--shard")
    g.add_argument("--shots-only", action="store_true")
    r = sub.add_parser("report"); r.add_argument("--write-registration", action="store_true")
    a = ap.parse_args(argv)
    sd.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    s10.MAPS[:] = sd.MAPS
    sd.CORPUS = a.corpus
    return {"collect": cmd_collect, "choose": cmd_choose, "freeze": cmd_freeze, "gate": cmd_gate, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
