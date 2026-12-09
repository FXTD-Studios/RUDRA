#!/usr/bin/env python3
"""1.5 Step 14: colour kept in highlights (configs/experiments/step14_highlight_colour_1_5.json).

How the 1.5 shoulder's lift is shared between the three channels, and whether bright saturated highlights may reach
past Rec.709 into P3. Chosen on the training pairs' train/val splits; gated on the frozen Meridian frames.

    python tools/step14_highlight_colour.py collect --split train [--shard 0/6]
    python tools/step14_highlight_colour.py collect --split val   [--shard 0/6]
    python tools/step14_highlight_colour.py choose                 # val -> (a, b); reports/step14/choose.md
    python tools/step14_highlight_colour.py freeze                 # writes the choice into the registration
    python tools/step14_highlight_colour.py gate                   # Meridian frozen frames (+ moves, reported)
    python tools/step14_highlight_colour.py flicker --video D:\\video
    python tools/step14_highlight_colour.py report [--write-registration]

`gate` and `flicker` refuse to run until `freeze` has written the choice into the registration.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
import time
import zlib
from collections import defaultdict
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))
import step9_baselines as b9  # noqa: E402
import step10_baselines as s10  # noqa: E402
import step16_source_curve as sd  # noqa: E402   (units and frame readers shared with Step 16)

EXP = REPO / "configs" / "experiments" / "step14_highlight_colour_1_5.json"
OUT = REPO / "reports" / "step14"
WIDTH = 960
KNEE = 165.0 / 255.0
P3_TOL = 1e-3      # of the pixel's max: Step 10's 4-decimal Rec.709->2020 matrix puts black channels a hair below 0
A_GRID = (0.0, 0.25, 0.5, 0.75, 1.0)
B_GRID = (0.0, 0.1, 0.2, 0.35)
W2020 = np.array([0.2627, 0.6780, 0.0593])
M2020_P3 = np.array([[1.3435783, -0.2821797, -0.0613986],
                     [-0.0652975, 1.0757879, -0.0104905],
                     [0.0028218, -0.0195985, 1.0167767]])
LMS = np.array([[1688, 2146, 262], [683, 2951, 462], [99, 309, 3688]]) / 4096.0
ICTCP = np.array([[2048, 2048, 0], [6610, -13613, 7003], [17933, -17390, -543]]) / 4096.0


# ================================================================================================ the rules
def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def render(codes: np.ndarray, a: float, b: float) -> np.ndarray:
    """SDR codes (H, W, 3) 0..1 -> BT.2020 nits. a = 0, b = 0 is today's shoulder exactly."""
    codes = np.asarray(codes, np.float64)
    disp = codes ** 2.4
    t_ch = np.clip((codes - KNEE) / (1.0 - KNEE), 0.0, 1.0)
    m = codes.max(-1, keepdims=True)
    t_mx = np.clip((m - KNEE) / (1.0 - KNEE), 0.0, 1.0)
    log_g = (1.0 - a) * 2.0 * t_ch ** 3 + a * 2.0 * t_mx ** 3
    out = (disp * np.exp2(log_g)) @ np.asarray(s10.M709_2020, np.float64).T * 203.0
    if b > 0:
        n = codes.min(-1, keepdims=True)
        sat = np.where(m > 1e-6, (m - n) / np.maximum(m, 1e-6), 0.0)
        w = smoothstep(200 / 255, 1.0, m) * smoothstep(0.4, 0.9, sat)
        f = 1.0 + b * w
        Y = out @ W2020
        c = out - Y[..., None]
        pc = c @ M2020_P3.T                                       # chroma in P3 (white maps to white)
        neg = np.where(pc < -1e-12, Y[..., None] / np.maximum(-pc, 1e-12), np.inf)
        fmax = np.maximum(neg.min(-1, keepdims=True), 1.0)       # the P3 boundary along the same line
        f = np.maximum(np.minimum(f, fmax * (1.0 - 1e-6)), 1.0)   # never less saturated than before
        out = np.where(w > 0, Y[..., None] + f * c, out)       # untouched (bit for bit) where the push is 0
    return out


def below_knee(codes) -> np.ndarray:
    return np.asarray(codes).max(-1) <= KNEE + 1e-9


def outside_p3(nits2020: np.ndarray) -> int:
    p = nits2020 @ M2020_P3.T
    return int((p.min(-1) < -P3_TOL * np.maximum(p.max(-1), 1e-9)).sum())


def ictcp(nits2020: np.ndarray) -> np.ndarray:
    lms = np.maximum(nits2020 @ LMS.T, 0.0)
    return b9_pq(lms) @ ICTCP.T


def b9_pq(nits):
    m1, m2, c1, c2, c3 = 2610 / 16384, 2523 / 32, 3424 / 4096, 2413 / 128, 2392 / 128
    y = np.clip(nits / 10000.0, 0.0, 1.0) ** m1
    return ((c1 + c2 * y) / (1.0 + c3 * y)) ** m2


def delta_e_itp(p, t):
    a, b_ = ictcp(p), ictcp(t)
    d = a - b_
    return 720.0 * np.sqrt(d[..., 0] ** 2 + (0.5 * d[..., 1]) ** 2 + d[..., 2] ** 2)


def delta_e_itp_colour(p, t):
    """Delta E ITP with the intensity taken from the truth: what is left is colour (Ct, Cp) alone."""
    d = ictcp(p) - ictcp(t)
    return 720.0 * np.sqrt((0.5 * d[..., 1]) ** 2 + d[..., 2] ** 2)


def skin_mask(codes):
    c = np.asarray(codes, np.float64)
    m, n = c.max(-1), c.min(-1)
    sat = np.where(m > 1e-6, (m - n) / np.maximum(m, 1e-6), 0.0)
    r, g, bb = c[..., 0], c[..., 1], c[..., 2]
    d = np.maximum(m - n, 1e-9)
    h = np.where(m == r, ((g - bb) / d) % 6, np.where(m == g, (bb - r) / d + 2, (r - g) / d + 4)) * 60.0
    return (h >= 0) & (h <= 50) & (sat >= 0.1) & (sat <= 0.6)


def measure(codes, true2020, a, b, k) -> dict:
    """One rule on one frame, against the truth, with the shoulder's exposure k."""
    pred = render(codes, a, b) * k
    m = codes.max(-1)
    hl, hl230 = m > KNEE, m >= 230 / 255
    sk = hl & skin_mask(codes)
    out = {"outside_p3": outside_p3(pred / k), "n_hl": int(hl.sum()), "n_hl230": int(hl230.sum()), "n_skin": int(sk.sum())}
    if hl.any():
        de = delta_e_itp(pred[hl], true2020[hl])
        out["de_hl"] = float(de.mean())
        out["de_hl_colour"] = float(delta_e_itp_colour(pred[hl], true2020[hl]).mean())
        out["de_hl230"] = float(delta_e_itp(pred[hl230], true2020[hl230]).mean()) if hl230.any() else None
        out["de_skin"] = float(delta_e_itp(pred[sk], true2020[sk]).mean()) if sk.any() else None
    r = b9.score(pred @ b9.W2020, true2020 @ b9.W2020, m)
    out["pu_-3ev"], out["pu_+3ev"] = r["pu_-3ev"], r["pu_+3ev"]
    return out


def shoulder_k(codes, true2020):
    base = render(codes, 0.0, 0.0)
    return s10.fit(base @ b9.W2020, true2020 @ b9.W2020, codes.max(-1))


def rid(a, b) -> str:
    return f"a{a:g}_b{b:g}"


# ================================================================================================ commands
def _out(name, shard):
    OUT.mkdir(parents=True, exist_ok=True)
    return OUT / (f"{name}.jsonl" if shard is None else f"{name}_s{shard[0]}of{shard[1]}.jsonl")


def _rows(pattern):
    last = {}
    for p in sorted(OUT.glob(pattern)):
        for l in p.read_text(encoding="utf-8").splitlines():
            if l.strip():
                r = json.loads(l)
                last[r["unit"]] = r
    return list(last.values())


def cmd_collect(a):
    if a.split not in ("train", "val"):
        sys.exit("collect reads the train and val splits only; Meridian is for `gate`")
    shard = sd._shard_of(a)
    out = _out(f"collect_{a.split}", shard)
    done = {json.loads(l)["unit"] for l in out.read_text(encoding="utf-8").splitlines() if l.strip()} if out.exists() else set()
    todo = [u for u in sd._units(a.split, shard) if u["unit"] not in done]
    t0, n = time.time(), 0
    with out.open("a", encoding="utf-8") as f:
        for u in todo:
            if a.budget and (time.time() - t0) / 60 > a.budget:
                break
            s, h = u["frames"][len(u["frames"]) // 2]
            row = {"unit": u["unit"], "scene": u["scene"], "source": u["source"], "split": a.split, "truth": u["primaries"]}
            fr = sd.read_frame(s, h, u["primaries"], WIDTH)
            k = None if fr is None else shoulder_k(*fr)
            if fr is None or k is None:
                row["skipped"] = "unreadable" if fr is None else "no mid-tones for the exposure fit"
            else:
                codes, true = fr
                row["rules"] = {rid(x, y): measure(codes, true, x, y, k) for x in A_GRID for y in B_GRID}
            f.write(json.dumps(row) + "\n")
            f.flush()
            n += 1
    left = len(todo) - n
    print(f"{a.split}{'' if not shard else f' shard {shard[0]}/{shard[1]}'}: {n} units this run, "
          + ("all units collected" if left == 0 else f"{left} left: run again"), flush=True)
    return 0


def _mean(rows, r, key):
    v = [x["rules"][r][key] for x in rows if x["rules"][r].get(key) is not None]
    return float(np.mean(v)) if v else None


def cmd_choose(a):
    tr = [r for r in _rows("collect_train*.jsonl") if "rules" in r and r["rules"]["a0_b0"]["n_hl"] >= 200]
    va = [r for r in _rows("collect_val*.jsonl") if "rules" in r and r["rules"]["a0_b0"]["n_hl"] >= 200]
    if not tr or not va:
        sys.exit("collect train and val first")
    base = rid(0, 0)
    L = ["# Step 14 development (train ranks, val chooses)", "",
         f"Units with >= 200 highlight pixels: train {len(tr)}, val {len(va)}.", "",
         "| rule | train dE ITP hl | val dE ITP hl | val dE skin | val PU -3 EV vs shoulder | val PU +3 EV vs shoulder | val pixels outside P3 |",
         "|---|---|---|---|---|---|---|"]
    table = {}
    for x in A_GRID:
        for y in B_GRID:
            r = rid(x, y)
            d3 = np.mean([v["rules"][r]["pu_-3ev"] - v["rules"][base]["pu_-3ev"] for v in va])
            d3p = np.mean([v["rules"][r]["pu_+3ev"] - v["rules"][base]["pu_+3ev"] for v in va])
            table[r] = {"a": x, "b": y, "train_de": _mean(tr, r, "de_hl"), "val_de": _mean(va, r, "de_hl"),
                        "val_skin": _mean(va, r, "de_skin"), "val_pu_-3": float(d3), "val_pu_+3": float(d3p),
                        "val_outside_p3": int(sum(v["rules"][r]["outside_p3"] for v in va))}
            t = table[r]
            L.append(f"| {r} | {t['train_de']:.3f} | {t['val_de']:.3f} | {t['val_skin'] if t['val_skin'] is None else round(t['val_skin'], 3)} "
                     f"| {d3:+.3f} | {d3p:+.3f} | {t['val_outside_p3']} |")
    # a on all val sources at b = 0; then b on the BT.2020-truth val units (FXTD val) with that a; PU guard on all val
    ok = lambda t: t["val_pu_-3"] >= -0.1 and t["val_pu_+3"] >= -0.1
    a_pick = min((table[rid(x, 0.0)] for x in A_GRID if ok(table[rid(x, 0.0)])),
                 key=lambda t: (round(t["val_de"], 6), abs(t["a"])))["a"]
    wide = [v for v in va if v["truth"] == "2020"]
    b_scores = {}
    for y in B_GRID:
        r = rid(a_pick, y)
        if ok(table[r]) and table[r]["val_outside_p3"] == 0:
            b_scores[y] = _mean(wide, r, "de_hl") if wide else None
    b_pick = 0.0
    if wide:
        b_pick = min(b_scores, key=lambda y: (round(b_scores[y], 6), y))
    ch = {"a": a_pick, "b": b_pick, "rule": rid(a_pick, b_pick), "val_units": len(va), "val_bt2020_units": len(wide),
          "b_scores_on_bt2020_val": b_scores, "table": table, "date": time.strftime("%Y-%m-%d")}
    (OUT / "choice.json").write_text(json.dumps(ch, indent=1), encoding="utf-8")
    L += ["", f"**Chosen: a = {a_pick:g}, b = {b_pick:g}** (a on all val units at b = 0; b on {len(wide)} BT.2020-truth val "
              f"units; PU21 guard within 0.1 dB of the shoulder on val).", ""]
    L += [f"b on BT.2020-truth val: " + ", ".join(f"b={y:g}: {v:.3f}" for y, v in b_scores.items() if v is not None)]
    (OUT / "choose.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    return 0


def cmd_freeze(a):
    ch = json.loads((OUT / "choice.json").read_text(encoding="utf-8"))
    reg = json.loads(EXP.read_text(encoding="utf-8"))
    if reg.get("frozen_choice") and (reg["frozen_choice"]["a"], reg["frozen_choice"]["b"]) != (ch["a"], ch["b"]):
        sys.exit("a different choice is already frozen: stop and look into it before going on")
    reg.setdefault("frozen_choice", {"frozen": time.strftime("%Y-%m-%d"), "a": ch["a"], "b": ch["b"],
                                     "note": "chosen on train/val only, before any Meridian or check-shot scoring"})
    EXP.write_text(json.dumps(reg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"frozen: a={ch['a']:g} b={ch['b']:g}")
    return 0


def _frozen():
    fz = json.loads(EXP.read_text(encoding="utf-8")).get("frozen_choice")
    if not fz:
        sys.exit("no frozen choice in the registration: run `choose`, review, then `freeze`")
    return fz["a"], fz["b"]


def cmd_gate(a):
    ga, gb = _frozen()
    items = [it for it in json.loads((REPO / "configs" / "compare_set_step10.json").read_text(encoding="utf-8"))["items"]
             if it["kind"] in ("meridian", "moves")]
    out = _out("gate", None)
    done = {json.loads(l)["unit"] for l in out.read_text(encoding="utf-8").splitlines() if l.strip()} if out.exists() else set()
    with out.open("a", encoding="utf-8") as f:
        for it in items:
            key = f"{it['kind']}|{it['sdr_path']}"
            if key in done:
                continue
            fr = sd.read_frame(it["sdr_path"], it["hdr_path"], "2020" if it["kind"] == "meridian" else "709", WIDTH)
            row = {"unit": key, "kind": it["kind"], "shot": it["shot"]}
            k = None if fr is None else shoulder_k(*fr)
            if fr is None or k is None:
                row["skipped"] = "unreadable" if fr is None else "no mid-tones"
            else:
                codes, true = fr
                r1, r2 = render(codes, ga, gb), render(codes, ga, gb)
                sh = render(codes, 0.0, 0.0)
                bk = below_knee(codes)
                row.update({"rule": measure(codes, true, ga, gb, k), "shoulder": measure(codes, true, 0.0, 0.0, k),
                            "below_knee_equal": bool(np.array_equal(r1[bk], sh[bk])),
                            "same_output": hashlib.sha256(r1.tobytes()).digest() == hashlib.sha256(r2.tobytes()).digest()})
            f.write(json.dumps(row) + "\n")
            f.flush()
    print(f"gate frames: {len(items)}")
    return 0


def cmd_flicker(a):
    ga, gb = _frozen()
    import step10_flicker as fl
    reg10 = json.loads((REPO / "configs" / "experiments" / "step10_time_aware_residual_1_5.json").read_text(encoding="utf-8"))
    frozen = {r["shot"]: r["sha256"] for r in reg10["baselines_measured"]["check_shots"]["shots"]}
    rows = []
    for name in sorted(frozen):
        mv = Path(a.video) / name
        if hashlib.sha256(mv.read_bytes()).hexdigest() != frozen[name]:
            sys.exit(f"{name} is not the frozen check shot")
        m = fl.Meter()
        for fr in fl.frames(mv, a.width):
            m.add(fr, render(fr.astype(np.float32) / 255.0, ga, gb))
        p, n = m.p95()
        rows.append({"shot": name, "t_p95_stops": p, "pixels": n, "pass": None if p is None else p <= fl.LIMIT})
        print(json.dumps(rows[-1]), flush=True)
    (OUT / "flicker.json").write_text(json.dumps(rows, indent=1), encoding="utf-8")
    return 0


def cmd_report(a):
    ga, gb = _frozen()
    rows = [r for r in _rows("gate.jsonl") if "rule" in r]
    res = {"a": ga, "b": gb}
    lines = ["# Step 14 gate", "", f"Rule a = {ga:g}, b = {gb:g} (frozen) against the shoulder.", ""]
    for kind in ("meridian", "moves"):
        R = [r for r in rows if r["kind"] == kind and r["shoulder"]["n_hl"] >= 200]
        if not R:
            continue
        def boot(key, sub=None):
            dd = defaultdict(list)
            for r in R:
                x, y = r["rule"].get(key), r["shoulder"].get(key)
                if x is not None and y is not None:
                    dd[r["shot"]].append(x - y)
            return s10.cluster_bootstrap(dd) if dd else (None, None, None)
        de, p3m, p3p, sk = boot("de_hl"), boot("pu_-3ev"), boot("pu_+3ev"), boot("de_skin")
        de230 = boot("de_hl230")
        dec = boot("de_hl_colour")
        allR = [r for r in rows if r["kind"] == kind]
        g = {"frames": len(R), "de_hl": de, "de_hl230": de230, "de_hl_colour": dec, "pu_-3": p3m, "pu_+3": p3p, "skin": sk,
             "outside_p3": int(sum(r["rule"]["outside_p3"] for r in allR)),
             "below_knee_equal": all(r["below_knee_equal"] for r in allR), "same_output": all(r["same_output"] for r in allR)}
        res[kind] = g
        fmt = lambda t: "—" if t[0] is None else f"{t[0]:+.3f} [{t[1]:+.3f}, {t[2]:+.3f}]"
        lines += [f"## {kind} ({len(R)} frames with >= 200 highlight pixels{', gated' if kind == 'meridian' else ', reported'})", "",
                  "| measure | rule minus shoulder | needs |", "|---|---|---|",
                  f"| (1) dE ITP, highlights | {fmt(de)} | upper end < 0 |",
                  f"| dE ITP, code 230+ (reported) | {fmt(de230)} | |",
                  f"| dE ITP colour only, I from the truth (reported) | {fmt(dec)} | |",
                  f"| (2) below the knee bit-identical | {g['below_knee_equal']} | true |",
                  f"| (3) pixels outside P3 | {g['outside_p3']} | 0 |",
                  f"| (4) PU21 -3 / +3 EV | {fmt(p3m)} / {fmt(p3p)} | lower ends > -0.1 |",
                  f"| (5) skin dE ITP | {fmt(sk)} | upper end < +0.5 |",
                  f"| (7) same output | {g['same_output']} | true |", ""]
    fl = json.loads((OUT / "flicker.json").read_text(encoding="utf-8")) if (OUT / "flicker.json").is_file() else []
    res["flicker"] = fl
    m = res.get("meridian")
    parts = None
    if m:
        parts = [m["de_hl"][2] is not None and m["de_hl"][2] < 0, m["below_knee_equal"], m["outside_p3"] == 0,
                 m["pu_-3"][1] > -0.1 and m["pu_+3"][1] > -0.1, m["skin"][2] is None or m["skin"][2] < 0.5,
                 bool(fl) and all(r["pass"] is not False for r in fl), m["same_output"]]
    res["gate_pass"] = bool(parts) and all(parts)
    lines += ["(6) flicker: " + (", ".join(f"{r['shot']} {r['t_p95_stops']:.3f}" if r['t_p95_stops'] is not None else f"{r['shot']} —" for r in fl) if fl else "not measured"),
              "", f"**Gate: {'passes' if res['gate_pass'] else 'does not pass'}.**"]
    (OUT / "gate.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    (OUT / "gate.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    print("\n".join(lines))
    if a.write_registration:
        reg = json.loads(EXP.read_text(encoding="utf-8"))
        reg[f"result_{time.strftime('%Y_%m_%d')}"] = {"tool": "tools/step14_highlight_colour.py report", **res}
        EXP.write_text(json.dumps(reg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--path-map", action="append", default=[])
    ap.add_argument("--corpus", default=sd.CORPUS)
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("collect"); c.add_argument("--split", required=True); c.add_argument("--shard")
    c.add_argument("--budget", type=float, default=0.0)
    sub.add_parser("choose"); sub.add_parser("freeze"); sub.add_parser("gate")
    fk = sub.add_parser("flicker"); fk.add_argument("--video", default="D:\\video"); fk.add_argument("--width", type=int, default=960)
    r = sub.add_parser("report"); r.add_argument("--write-registration", action="store_true")
    a = ap.parse_args(argv)
    sd.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    s10.MAPS[:] = sd.MAPS
    sd.CORPUS = a.corpus
    return {"collect": cmd_collect, "choose": cmd_choose, "freeze": cmd_freeze, "gate": cmd_gate,
            "flicker": cmd_flicker, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
