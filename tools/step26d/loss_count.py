#!/usr/bin/env python3
"""Step 26d, before Experiment 2c: where Experiment 2's confidence loses the visible reflection (research diagnostic,
development data only: val composites). Changes nothing; reads Experiment 2's code (layer_coherence v11) unchanged.

For each visible-reflection pixel, by the reflection's share of the master's light (RESULTS_EXP2B.md bins), it records
the furthest stage any covering tile reached, over both gaps:
  0 low energy   tile std(S) under energy_k x noise
  1 no pair      no consistent pair (s+ ~ -s-) among the 8 strongest off-zero peaks of each surface
  2 too short    pair found but a shift under min_shift_px
  3 low NCC      min(NCC+, NCC-) at or under rho_lo
  4 accepted     E > 0
and then, on the pixel itself: Eh without the per-pixel gain, Eh with it, and C2 with and without 'scene' protection.
Also: the class shares of the pixel's observations (scene / invalid / two / static) and the true per-frame motion of
the reflection against the background (pane drift_px, at half size).

    python tools/step26d/loss_count.py [--items val_0003 ...] [--frames 2 4 6]
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import step26d.layer_coherence as lc  # noqa: E402
import step26d.motion_confidence as mc  # noqa: E402

b, gc = mc.b, mc.gc
OUT = REPO / "reports" / "step26d" / "exp2c" / "loss_count"
BINS = [0.0, 0.05, 0.10, 0.20, 1e9]
STAGES = ["low energy", "no pair", "too short", "low NCC", "accepted"]


def coherence_stages(S_t, S_p, S_m, sig_t):
    """layer_coherence.coherence, instrumented: the stage map (max over covering tiles), Eh with and without the gain,
    and the accepted tiles' shift magnitude."""
    S2 = lc.SET2
    h, w = S_t.shape
    T = int(np.clip(round(w / 10), 24, S2["tile"]))
    st = T // 2
    stage = np.zeros((h, w), np.int8)
    num_g = np.zeros((h, w), np.float32)
    num_n = np.zeros((h, w), np.float32)
    den = np.full((h, w), 1e-6, np.float32)
    wt = lc.hann(T).astype(np.float32) + 1e-3
    mags = []
    for y0 in range(0, max(1, h - T + 1), st):
        for x0 in range(0, max(1, w - T + 1), st):
            sl = (slice(y0, y0 + T), slice(x0, x0 + T))
            a = S_t[sl]
            den[sl] += wt
            s = 0
            if a.std() >= S2["energy_k"] * float(np.median(sig_t[sl])):
                s = 1
                op, om = S_p[sl], S_m[sl]
                pair = lc.paired_shifts(a, op, om)
                if pair is not None:
                    sp, sm, np_, nm = pair
                    mag = 0.5 * (np.linalg.norm(sp) + np.linalg.norm(sm))
                    s = 2
                    if min(np.linalg.norm(sp), np.linalg.norm(sm)) >= S2["min_shift_px"] and \
                            np.linalg.norm(sp + sm) <= max(S2["consistency_px"], S2["consistency_rel"] * mag):
                        s = 3
                        r = min(np_, nm)
                        E = float(np.clip((r - S2["rho_lo"]) / (S2["rho_hi"] - S2["rho_lo"]), 0, 1))
                        if E > 0:
                            s = 4
                            mags.append(float(mag))
                            sg = np.maximum(sig_t[sl], 1e-6)
                            g = None
                            for o_, s_ in ((op, sp), (om, sm)):
                                M = np.float32([[1, 0, -s_[0]], [0, 1, -s_[1]]])
                                osh = cv2.warpAffine(o_, M, (T, T), flags=cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
                                gi = cv2.GaussianBlur((np.abs(a - o_) - np.abs(a - osh)).astype(np.float32), (0, 0),
                                                      S2["gain_blur_frac"] * T) / sg
                                g = gi if g is None else np.minimum(g, gi)
                            gp = np.clip((g - S2["gain_lo"]) / (S2["gain_hi"] - S2["gain_lo"]), 0, 1)
                            num_g[sl] += wt * E * gp
                            num_n[sl] += wt * E
            stage[sl] = np.maximum(stage[sl], s)
    return stage, num_n / den, num_g / den, mags


def finish(sh, a_t, Eh, prot_on, full_hw):
    n = max(a_t["n"], 1)
    prot = a_t["counts"]["scene"] / n
    C = Eh * (np.clip(1 - prot / lc.SET2["protect_max"], 0, 1) if prot_on else 1.0)
    C = cv2.GaussianBlur(C.astype(np.float32), (0, 0), mc.SET["c_blur_px"])
    return np.clip(C, 0, 1)   # half size


def item(rid, frames):
    gc.MAPS[:] = mc.MAPS
    rec = {json.loads(l)["id"]: json.loads(l) for l in
           open(mc.MNT + "/rudra_reflection_composites_1_5/recipes.jsonl", encoding="utf-8")}[rid]
    if rec["split"] not in ("val", "train") or not rec["pane"]:
        return None
    L = gc.layers(rec)
    codes = [gc.to_sdr(L["base"][i] + L["spec"][i]) for i in range(L["base"].shape[0])]
    sh = mc.Shot(codes)
    sh.calibrate(list(range(sh.n)))
    A = {t: lc.analyse(sh, t) for t in range(sh.n)}
    rows = []
    for t in frames:
        stage = np.zeros((sh.h, sh.w), np.int8)
        En = Eg = None
        mags = []
        for g in lc.SET2["gaps"]:
            if (t + g) not in A or (t - g) not in A:
                continue
            Sp, Sm = lc.onto_t(sh, t, t + g, A[t + g]["S"]), lc.onto_t(sh, t, t - g, A[t - g]["S"])
            s, en, eg, mg = coherence_stages(A[t]["S"], Sp, Sm, A[t]["sig"])
            stage = np.maximum(stage, s)
            En = en if En is None else np.maximum(En, en)
            Eg = eg if Eg is None else np.maximum(Eg, eg)
            mags += mg
        C_np = finish(sh, A[t], Eg, False, None)
        C = finish(sh, A[t], Eg, True, None)
        truth = L["base"][t]
        m_lin = b.lin_of(codes[t])
        vis_f = (L["matte"] > 0.5) & (L["spec"][t].max(-1) > 0.02 * np.maximum(truth.max(-1), 1e-3))
        a_f = (L["spec"][t] @ mc.Y) / np.maximum(lc.lum(m_lin), 1e-6)
        vis = mc.half(vis_f.astype(np.float32)) > 0.5
        a_h = mc.half(a_f.astype(np.float32))
        n = max(A[t]["n"], 1)
        cls = {c: A[t]["counts"][c] / n for c in ("scene", "invalid", "two", "static")}
        bins = np.clip(np.digitize(a_h, BINS) - 1, 0, len(BINS) - 2)
        row = {"t": t, "drift_half_px": float(0.5 * np.hypot(*rec["pane"]["drift_px"])), "accepted_shift_median":
               float(np.median(mags)) if mags else None, "bins": {}}
        for i in range(len(BINS) - 1):
            p = vis & (bins == i)
            k = int(p.sum())
            if not k:
                continue
            row["bins"][f"b{i}"] = {"n": k, "stage": [float((stage[p] == s).mean()) for s in range(5)],
                                    "Eh_nogain_over_0_5": float((En[p] > 0.5).mean()),
                                    "Eh_over_0_5": float((Eg[p] > 0.5).mean()),
                                    "C_noprot_over_0_5": float((C_np[p] > 0.5).mean()),
                                    "C_over_0_5": float((C[p] > 0.5).mean()),
                                    **{f"cls_{c}": float(v[p].mean()) for c, v in cls.items()},
                                    "S_over_Y": float(np.median(A[t]["S"][p] / np.maximum(sh.Yh[t][p], 1e-6))),
                                    "a_true": float(np.median(a_h[p]))}
        rows.append(row)
    res = {"id": rid, "set2_sha": lc.SET2_SHA, "rows": rows}
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / f"{rid}.json").write_text(json.dumps(res), encoding="utf-8")
    return res


def summary():
    items = [json.loads(f.read_text(encoding="utf-8")) for f in sorted(OUT.glob("val_*.json"))]
    out = {"clips": len(items), "bins": {}}
    for i in range(len(BINS) - 1):
        rr = [b_ for it in items for r in it["rows"] for k, b_ in r["bins"].items() if k == f"b{i}"]
        n = sum(r["n"] for r in rr)
        if not n:
            continue
        wavg = lambda k: float(sum(r[k] * r["n"] for r in rr) / n)  # noqa: E731
        out["bins"][f"b{i}"] = {"range": BINS[i:i + 2], "pixels": n,
                                "stage": {STAGES[s]: float(sum(r["stage"][s] * r["n"] for r in rr) / n) for s in range(5)},
                                **{k: wavg(k) for k in ("Eh_nogain_over_0_5", "Eh_over_0_5", "C_noprot_over_0_5",
                                                        "C_over_0_5", "cls_scene", "cls_invalid", "cls_two",
                                                        "cls_static", "S_over_Y", "a_true")}}
    dr = [r["drift_half_px"] for it in items for r in it["rows"]]
    sh_ = [r["accepted_shift_median"] for it in items for r in it["rows"] if r["accepted_shift_median"] is not None]
    out["drift_half_px_per_frame"] = {"median": float(np.median(dr)), "p10": float(np.percentile(dr, 10)),
                                      "p90": float(np.percentile(dr, 90))}
    out["accepted_shift_median_px"] = float(np.median(sh_)) if sh_ else None
    (OUT / "summary.json").write_text(json.dumps(out, indent=1), encoding="utf-8")
    print(json.dumps(out, indent=1))


def main(argv=None):
    from concurrent.futures import ProcessPoolExecutor
    ap = argparse.ArgumentParser()
    ap.add_argument("--items", nargs="*", default=[])
    ap.add_argument("--frames", type=int, nargs="*", default=[2, 4, 6])
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--max", type=int, default=12)
    ap.add_argument("--summary", action="store_true")
    a = ap.parse_args(argv)
    if a.summary:
        return summary()
    recs = [json.loads(l) for l in open(mc.MNT + "/rudra_reflection_composites_1_5/recipes.jsonl", encoding="utf-8")]
    ids = a.items or [r["id"] for r in recs if r["split"] == "val" and r["pane"]]
    todo = [i for i in ids if not (OUT / f"{i}.json").exists()][:a.max]
    with ProcessPoolExecutor(a.workers) as ex:
        for r in ex.map(item, todo, [a.frames] * len(todo)):
            print(" ", r and r["id"], flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
