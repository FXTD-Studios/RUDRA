"""A1 (10 Dec 2026): the registered gates and the report, from tools/dead_pixel_eval/results/a1_*.json.

usage: a1_report.py RESULTS_DIR OUT.md [--with-outside]
"""
import argparse, glob, json, os
import numpy as np

MOVING = ["04V", "09V", "Porch", "fire", "testwindow", "water"]
STATIC = ["Porch_static", "testwindow_static"]
OUTSIDE = ["Netflix_TunnelFlag", "Netflix_FoodMarket", "Netflix_SquareAndTimelapse", "Netflix_DinnerScene",
           "Netflix_BarScene", "Netflix_ToddlerFountain"]
GATE_DELIV = ["lossless", "prores422", "h264_cam"]
ORDER = ["lossless", "prores422", "h264_cam", "h264_web", "hevc_web"]
DEC5 = {"lossless": (99, 96), "prores422": (99, 91), "h264_cam": (98, 90), "h264_web": (94, 83), "hevc_web": (72, 57)}
SEED, DRAWS = 20261210, 20000


def load(d, name):
    p = os.path.join(d, f"a1_{name}.json")
    return json.load(open(p)) if os.path.exists(p) else []


def pct(a, b):
    return 100.0 * a / b if b else float("nan")


def boot(per_shot, key_hit, key_all):
    """Share pooled over shots, and the 2.5 % end of a bootstrap over shots."""
    hits = np.array([s[0] for s in per_shot], float); alls = np.array([s[1] for s in per_shot], float)
    rng = np.random.default_rng(SEED)
    idx = rng.integers(0, len(hits), size=(DRAWS, len(hits)))
    shares = hits[idx].sum(1) / np.maximum(alls[idx].sum(1), 1)
    return 100 * hits.sum() / alls.sum(), 100 * np.percentile(shares, 2.5), 100 * np.percentile(shares, 97.5)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("results"); ap.add_argument("out"); ap.add_argument("--with-outside", action="store_true")
    a = ap.parse_args()
    groups = {"moving": MOVING + (OUTSIDE if a.with_outside else [])}
    rows = {n: load(a.results, n) for n in MOVING + STATIC + OUTSIDE}
    app = lambda n: [r for r in rows[n] if r["reading"] == "app"]
    L = []
    L.append("# A1: the dead pixel finder on held-out footage (registered 10 Dec 2026)\n")
    L.append("Registration: `configs/experiments/a1_dead_pixels_heldout_1_5.json`. Finder: `native/core/src/dead_pixels.cpp` "
             "at 9869f2a, default options (logic unchanged since 5 Dec). Code: `tools/dead_pixel_eval/` "
             "(`gen_stream.py`, `evaluate_a1.py`, `real_lights.py`, `step_a1.sh`, this file).\n")
    # gates
    shots = [n for n in groups["moving"] if app(n)]
    per_ob, per_vi = [], []
    for n in shots:
        rs = [r for r in app(n) if r["delivery"] in GATE_DELIV]
        per_ob.append((sum(r["found_obvious"] for r in rs), sum(r["obvious"] for r in rs)))
        per_vi.append((sum(r["found_visible"] for r in rs), sum(r["visible"] for r in rs)))
    ob = boot(per_ob, 0, 1); vi = boot(per_vi, 0, 1)
    g1 = ob[0] >= 95 and ob[1] >= 90
    g2 = vi[0] >= 85 and vi[1] >= 80
    clean_und = [(n, r["model"], r["delivery"], r["reading"], r["false_on_clean_undoubted"])
                 for n in shots + [s for s in STATIC if rows[s]] for r in rows[n] if r["false_on_clean_undoubted"]]
    g3 = not clean_und
    real = {}
    for p in sorted(glob.glob(os.path.join(a.results, "a1_real", "real_*.json"))):
        d = json.load(open(p)); nm = os.path.splitext(d["source"])[0].replace("_1080p_10bit_96f", "")
        if nm in OUTSIDE and not a.with_outside:
            continue
        real[nm] = d
    g4_bad = [(n, s) for n, d in real.items() for s in d["spots"] if s["verdict"] == "scene" and s["doubt"] == "none"]
    g4 = not g4_bad
    L.append("## Gates\n")
    L.append("| gate | rule | measured | |\n|---|---|---|---|")
    L.append(f"| G1 | obvious faults found, moving shots, lossless + ProRes + camera H.264, both sensors: >= 95 %, lower end >= 90 % | "
             f"{ob[0]:.1f} % (95 % interval {ob[1]:.1f} to {ob[2]:.1f}) | {'pass' if g1 else '**fail**'} |")
    L.append(f"| G2 | visible faults found, same: >= 85 %, lower end >= 80 % | {vi[0]:.1f} % ({vi[1]:.1f} to {vi[2]:.1f}) | "
             f"{'pass' if g2 else '**fail**'} |")
    L.append(f"| G3 | no false alarm without a doubt with nothing planted, any sequence, delivery, reading | "
             f"{len(clean_und)} row(s): {', '.join(f'{n} {m} {d} {rd} ({k})' for n, m, d, rd, k in clean_und) or 'none'} | "
             f"{'pass' if g3 else '**fail**'} |")
    spots_txt = ", ".join("%s (%d,%d)" % (n, s["x"], s["y"]) for n, s in g4_bad) or "none"
    L.append(f"| G4 | real lights: no scene spot reported without a doubt on any source | "
             f"{len(g4_bad)}: {spots_txt} | {'pass' if g4 else '**fail**'} |")
    verdict = all([g1, g2, g3, g4])
    L.append(f"\n**Verdict: {'PASS' if verdict else 'FAIL'}.**\n")
    # per shot table
    L.append("## Per shot (reading as the app reads; both sensors pooled)\n")
    L.append("| shot | " + " | ".join(f"{d} obvious / visible" for d in ORDER) + " | true spots doubted |")
    L.append("|---|" + "---|" * (len(ORDER) + 1))
    for n in shots + [s for s in STATIC if rows[s]]:
        cells = []
        for d in ORDER:
            rs = [r for r in app(n) if r["delivery"] == d]
            if not rs:
                cells.append("–"); continue
            fo, o = sum(r["found_obvious"] for r in rs), sum(r["obvious"] for r in rs)
            fv, v = sum(r["found_visible"] for r in rs), sum(r["visible"] for r in rs)
            cells.append(f"{pct(fo, o):.0f} % / {pct(fv, v):.0f} %")
        td = sum(r["true_doubted"] for r in app(n)); fa = sum(r["found_any"] for r in app(n))
        L.append(f"| {n} | " + " | ".join(cells) + f" | {td} of {fa} |")
    # by delivery vs 5 Dec
    L.append("\n## Held-out against the 5 Dec tuning shots (moving shots, both sensors)\n")
    L.append("| delivery | obvious found: 5 Dec (tuning) | held-out | visible found: 5 Dec | held-out |\n|---|---|---|---|---|")
    for d in ORDER:
        rs = [r for n in shots for r in app(n) if r["delivery"] == d]
        fo, o = sum(r["found_obvious"] for r in rs), sum(r["obvious"] for r in rs)
        fv, v = sum(r["found_visible"] for r in rs), sum(r["visible"] for r in rs)
        L.append(f"| {d} | {DEC5[d][0]} % | {pct(fo, o):.0f} % ({fo}/{o}) | {DEC5[d][1]} % | {pct(fv, v):.0f} % ({fv}/{v}) |")
    # by kind
    L.append("\n## By fault kind (moving shots, all deliveries, visible faults)\n")
    kinds = {}
    for n in shots:
        for r in app(n):
            for pf in r["per_fault"]:
                if pf["vis"] < 0.05:
                    continue
                k = (pf["kind"], r["model"]); kinds.setdefault(k, [0, 0]); kinds[k][0] += pf["hit"]; kinds[k][1] += 1
    L.append("| kind | pixel-sharp | through the debayer |\n|---|---|---|")
    for k in ["hot_full", "hot_mid", "hot_weak", "dead", "couplet"]:
        c = [kinds.get((k, m), [0, 0]) for m in ("pixel", "bayer")]
        L.append(f"| {k} | {pct(*c[0]):.0f} % ({c[0][0]}/{c[0][1]}) | {pct(*c[1]):.0f} % ({c[1][0]}/{c[1][1]}) |")
    # fallback
    L.append("\n## The locked-off fallback\n")
    L.append("Rows where every spot the finder kept is marked *still area* (the finder fell back to its locked-off mode: "
             "pixel-sharp spots only, all doubted):\n")
    fb = {}
    for n in shots:
        for r in app(n):
            if r["found_any"] and r["true_doubted"] == r["found_any"]:
                fb.setdefault(n, []).append(f"{r['model']} {r['delivery']}")
    for n, v in fb.items():
        L.append(f"- {n}: {len(v)} of {len(app(n))} rows ({', '.join(v)})")
    if not fb:
        L.append("- none")
    # real lights
    L.append("\n## Real lights (the finder on the source files, no simulated sensor)\n")
    L.append("| source | read at | spots | scene, no doubt | scene, doubted | possible real fault |\n|---|---|---|---|---|---|")
    for n, d in real.items():
        L.append(f"| {n} | {d['bits_read']} bit | {len(d['spots'])} | {d['scene_undoubted']} | {d['scene_doubted']} | {d['possible_real']} |")
    # readings
    L.append("\n## Reading as the app reads against rgb24 (the 5 Dec reading)\n")
    L.append("| delivery | obvious found, app | rgb24 |\n|---|---|---|")
    for d in ORDER:
        o = {}
        for rd in ("app", "rgb24"):
            rs = [r for n in shots for r in rows[n] if r["delivery"] == d and r["reading"] == rd]
            o[rd] = (sum(r["found_obvious"] for r in rs), sum(r["obvious"] for r in rs))
        L.append(f"| {d} | {pct(*o['app']):.1f} % | {pct(*o['rgb24']):.1f} % |")
    secs = [r["finder_seconds"] / 2 for n in shots for r in app(n)]
    L.append(f"\nFinder time, 12 frames read: median {np.median(secs):.1f} s (Cowork VM, 4 cores).")
    redo = sum(r.get("bad_reads_redone", 0) > 0 for n in shots + STATIC for r in rows.get(n, []))
    L.append(f"\nRows that needed a damaged read redone (FFV1 CRC on the VM's D: mount): {redo}.")
    open(a.out, "w").write("\n".join(L) + "\n")
    print("\n".join(L[:12]))
    json.dump({"g1": ob, "g2": vi, "g3_rows": clean_und, "g4": [(n, s["x"], s["y"]) for n, s in g4_bad],
               "verdict": "PASS" if verdict else "FAIL"}, open(os.path.splitext(a.out)[0] + ".json", "w"), indent=1)


if __name__ == "__main__":
    main()
