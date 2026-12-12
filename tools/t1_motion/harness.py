"""T1 harness: H_block and H_block_local against Step 26d's H_feat, in Step 26d's own measure, on development data
only. Registered before any code ran: reports/t1_motion/RESULTS.md, section 0.

    python tools/t1_motion/harness.py comp  [--workers 3] [--budget 150]   # the 60 val composites (cached per clip)
    python tools/t1_motion/harness.py real  [--budget 150]                 # the three real no-glass dev plates
    python tools/t1_motion/harness.py summary                              # summary.json and the gate

With --t1d (section 11), the candidate is the C++ corner tracker (H_corner) instead of the block homographies;
its items, summary and the joint-pairs check go to items_t1d/ and summary_t1d.json.

Each command can be run again: finished items are cached in reports/t1_motion/items_*/.
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO / "tools" / "t1_motion"))
from step26d import motion_confidence as mc  # noqa: E402
import block_homography as bh  # noqa: E402
import corner_cpp as cc  # noqa: E402

OUT = REPO / "reports" / "t1_motion"
MODES = {"block": ("H_feat", "H_block", "H_block_local"),   # T1, T1b, T1c (sections 0, 4, 8)
         "t1d": ("H_feat", "H_corner")}                        # T1d (section 11)
ITEMS, EST, MODE = None, None, None


def configure(mode: str) -> None:
    """Which candidates run. The worker processes read the same choice from the environment."""
    global ITEMS, EST, MODE
    MODE, EST = mode, MODES[mode]
    os.environ["RUDRA_T1_MODE"] = mode
    # each version's results stay in their own folder (registration sections 1 and 4)
    ITEMS = OUT / (f"items_v{bh.SET['version']}" if mode == "block" else "items_t1d")


configure(os.environ.get("RUDRA_T1_MODE", "block"))


def run_set() -> dict:
    """What ran, recorded with every result."""
    if MODE == "block":
        return bh.SET
    return {"t1d": "tools/t1_motion/cpp (RESULTS.md section 11)", "library": cc.library_path().name}
RADIUS = 8              # 26d's SET["radius"]
REAL_RADIUS, REAL_EVERY = 2, 4
DEV = REPO / "tmp" / "step26d" / "dev"
REAL = ("FoodMarket", "SquareAndTimelapse", "TunnelFlag")


def maps_for(g_t, g_k, h, w):
    """Each estimator's map: where each pixel of t is found in k (NaN-free float32 maps), its time, and the
    homography where there is one."""
    out, ms, hs = {}, {}, {}
    for e in EST:
        t0 = time.perf_counter()
        if e == "H_block_local":
            loc = bh.h_block_local(g_t, g_k)
            out[e] = None if loc is None else (loc[0], loc[1])
        else:
            H = {"H_feat": lambda: mc.h_feat(g_t, g_k)[0], "H_block": lambda: bh.h_block(g_t, g_k)[0],
                 "H_corner": lambda: cc.h_corner(g_t, g_k)[0]}[e]()
            hs[e] = H
            out[e] = None if H is None else mc.h_map(H, h, w)
        ms[e] = time.perf_counter() - t0
    return out, ms, hs


def corner_gap(H1, H2, h, w) -> float:
    """Mean distance between where two homographies put the four corners of the frame (px)."""
    c = np.float64([[0, 0, 1], [w - 1, 0, 1], [0, h - 1, 1], [w - 1, h - 1, 1]]).T
    a, b = H1 @ c, H2 @ c
    return float(np.hypot(*(a[:2] / a[2] - b[:2] / b[2])).mean())


def err(Yk, Yt, mp, sel):
    d = np.abs(np.log2(np.maximum(mc.remap(Yk, *mp), 1e-6)) - np.log2(np.maximum(Yt, 1e-6)))
    ok = np.isfinite(d) & sel
    return float(d[ok].mean()) if ok.sum() > 100 else None


def comp_item(rid: str) -> dict:
    mc.gc.MAPS[:] = mc.MAPS
    out = ITEMS / f"comp_{rid}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    recs = {json.loads(l)["id"]: json.loads(l) for l in
            open(mc.MNT + "/rudra_reflection_composites_1_5/recipes.jsonl", encoding="utf-8")}
    rec = recs[rid]
    if rec["split"] != "val":
        raise SystemExit("development (val) composites only")
    L = mc.gc.layers(rec)
    n = L["base"].shape[0]
    codes = [mc.gc.to_sdr(L["base"][i] + L["spec"][i]) for i in range(n)]
    g = [mc.luma8(c) for c in codes]
    baseYh = [mc.half(bb @ mc.Y).astype(np.float32) for bb in L["base"]]
    pane = mc.half(L["matte"]) > 0.5
    h, w = baseYh[0].shape
    res = {"id": rid, "pane": bool(rec["pane"]), "set": run_set(), "frames": n,
           "base_align": {e: {"pane": [], "outside": []} for e in EST}, "seconds": {e: [] for e in EST},
           "failed": {e: 0 for e in EST}}
    if MODE == "t1d":
        res["pairs"] = []      # per pair: each estimator's error inside the pane, and the corner gap
    for t in range(n):
        for k in range(max(0, t - RADIUS), min(n, t + RADIUS + 1)):
            if k == t:
                continue
            maps, ms, hs = maps_for(g[t], g[k], h, w)
            pair = {"t": t, "k": k}
            for e in EST:
                res["seconds"][e].append(ms[e])
                if maps[e] is None:
                    res["failed"][e] += 1
                    continue
                for region, msk in (("pane", pane), ("outside", ~pane)):
                    v = err(baseYh[k], baseYh[t], maps[e], msk)
                    if v is not None:
                        res["base_align"][e][region].append(v)
                        if region == "pane":
                            pair[e] = v
            if MODE == "t1d":
                if hs.get("H_feat") is not None and hs.get("H_corner") is not None:
                    pair["gap_px"] = corner_gap(hs["H_feat"], hs["H_corner"], h, w)
                res["pairs"].append(pair)
    for e in EST:
        for region in ("pane", "outside"):
            v = res["base_align"][e][region]
            res["base_align"][e][region] = float(np.mean(v)) if v else None
        res["seconds"][e] = float(np.mean(res["seconds"][e]))
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def real_item(name: str) -> dict:
    out = ITEMS / f"real_{name}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    from step10_flicker import frames as movie_frames
    codes = list(movie_frames(DEV / f"{name}.mkv", 960))
    g = [mc.luma8(c) for c in codes]
    Yh = [mc.half(mc.b.lin_of(c) @ mc.Y).astype(np.float32) for c in codes]
    h, w = Yh[0].shape
    n = len(codes)
    res = {"id": name, "set": run_set(), "frames": n, "radius": REAL_RADIUS, "every": REAL_EVERY,
           "change": {e: [] for e in EST}, "identity": [], "seconds": {e: [] for e in EST}, "failed": {e: 0 for e in EST}}
    allpx = np.ones((h, w), bool)
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    for t in range(0, n, REAL_EVERY):
        for k in range(max(0, t - REAL_RADIUS), min(n, t + REAL_RADIUS + 1)):
            if k == t:
                continue
            maps, ms, _ = maps_for(g[t], g[k], h, w)
            res["identity"].append(err(Yh[k], Yh[t], (xx, yy), allpx))
            for e in EST:
                res["seconds"][e].append(ms[e])
                if maps[e] is None:
                    res["failed"][e] += 1
                    continue
                res["change"][e].append(err(Yh[k], Yh[t], maps[e], allpx))
    for e in EST:
        v = [x for x in res["change"][e] if x is not None]
        res["change"][e] = float(np.mean(v)) if v else None
        res["seconds"][e] = float(np.mean(res["seconds"][e]))
    res["identity"] = float(np.mean([x for x in res["identity"] if x is not None]))
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def cmd_comp(a) -> int:
    ids = [json.loads(l)["id"] for l in open(mc.MNT + "/rudra_reflection_composites_1_5/recipes.jsonl",
                                              encoding="utf-8") if json.loads(l)["split"] == "val"]
    todo = [i for i in ids if not (ITEMS / f"comp_{i}.json").exists()]
    print(f"{len(ids)} val composites, {len(todo)} to do", flush=True)
    t0 = time.time()
    with ProcessPoolExecutor(max(1, a.workers)) as ex:
        for r in ex.map(comp_item, todo):
            print(f"  {r['id']}: pane {r['pane']} {json.dumps(r['base_align'])} ({time.time() - t0:.0f} s)", flush=True)
            if a.budget and time.time() - t0 > a.budget:
                print("  budget reached: run again", flush=True)
                ex.shutdown(cancel_futures=True)
                return 3
    return 0


def cmd_real(a) -> int:
    t0 = time.time()
    for name in REAL:
        if (ITEMS / f"real_{name}.json").exists():
            continue
        r = real_item(name)
        print(f"  {name}: {json.dumps(r['change'])} identity {r['identity']:.3f} ({time.time() - t0:.0f} s)", flush=True)
        if a.budget and time.time() - t0 > a.budget:
            print("  budget reached: run again", flush=True)
            return 3
    return 0


def cmd_summary(a) -> int:
    items = [json.loads(p.read_text(encoding="utf-8")) for p in sorted(ITEMS.glob("comp_*.json"))]
    pane = [r for r in items if r["pane"]]
    nopane = [r for r in items if not r["pane"]]

    others = [e for e in EST if e != "H_feat"]

    def mean(rows, e, region):
        v = [r["base_align"][e][region] for r in rows if r["base_align"][e][region] is not None]
        return float(np.mean(v)) if v else None

    s = {"set": run_set(), "composites_val": {
        "clips": {"with_pane": len(pane), "without_pane": len(nopane)},
        "base_alignment_stop": {e: {"pane": mean(pane, e, "pane"), "outside": mean(items, e, "outside"),
                                    "no_pane_clips": mean(nopane, e, "outside")} for e in EST},
        "clips_better_than_H_feat_in_pane": {e: int(sum(r["base_align"][e]["pane"] < r["base_align"]["H_feat"]["pane"]
                                                        for r in pane if r["base_align"][e]["pane"] is not None
                                                        and r["base_align"]["H_feat"]["pane"] is not None))
                                             for e in others},
        "failed_pairs": {e: int(sum(r["failed"][e] for r in items)) for e in EST},
        "seconds_per_pair": {e: float(np.mean([r["seconds"][e] for r in items])) for e in EST}}}
    real = [json.loads(p.read_text(encoding="utf-8")) for p in sorted(ITEMS.glob("real_*.json"))]
    s["real"] = {r["id"]: {"change": r["change"], "identity": r["identity"], "failed": r["failed"]} for r in real}
    ba = s["composites_val"]["base_alignment_stop"]
    if len(pane) == 49 and ba[others[0]]["pane"] is not None:
        def g1(e):
            v = ba[e]["pane"]
            return "PASS" if v is not None and v <= ba["H_feat"]["pane"] and v <= 0.059 else "FAIL"
        s["gate"] = {f"G1_{e}": g1(e) for e in others}
    else:
        s["gate"] = "incomplete: " + f"{len(pane)} of 49 pane clips"
    if MODE == "t1d":
        # Section 6's joint-pairs check (pairs where both found a homography, per clip, then over clips) and the
        # corner gap between the two homographies on every pair where both found one.
        per = []
        for r in pane:
            both = [p for p in r["pairs"] if p.get("H_feat") is not None and p.get("H_corner") is not None]
            if both:
                per.append((np.mean([p["H_feat"] for p in both]), np.mean([p["H_corner"] for p in both]), len(both)))
        gaps = np.array([p["gap_px"] for r in items for p in r["pairs"] if "gap_px" in p])
        s["joint_pairs"] = {"clips": len(per), "pairs": int(sum(c[2] for c in per)),
                            "H_feat": float(np.mean([c[0] for c in per])) if per else None,
                            "H_corner": float(np.mean([c[1] for c in per])) if per else None}
        s["corner_gap_px"] = {"pairs": int(gaps.size), "mean": float(gaps.mean()), "median": float(np.median(gaps)),
                              "p95": float(np.percentile(gaps, 95)), "max": float(gaps.max()),
                              "share_under_0_1": float(np.mean(gaps < 0.1))} if gaps.size else None
    name = f"summary_v{bh.SET['version']}.json" if MODE == "block" else "summary_t1d.json"
    (OUT / name).write_text(json.dumps(s, indent=1), encoding="utf-8")
    print(json.dumps(s, indent=1))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("comp", "real", "summary"))
    ap.add_argument("--workers", type=int, default=3)
    ap.add_argument("--budget", type=float, default=150)
    ap.add_argument("--t1d", action="store_true", help="the C++ corner tracker (section 11) instead of H_block")
    a = ap.parse_args(argv)
    if a.t1d:
        configure("t1d")
    return {"comp": cmd_comp, "real": cmd_real, "summary": cmd_summary}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
