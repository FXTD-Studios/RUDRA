#!/usr/bin/env python3
"""Solution 1 prototype: Step 26b inside the drawn Reflection window, forced on, with a safety cap (research,
development data only; reports/step26d/RESULTS_WINDOW_CAP.md, whose section 0 registered the measure first).

The artist's window replaces 26b's automatic shot check. 26b's S (frame t less the second darkest of its neighbours
lined up on the background) is then capped:
  1. smooth floor   S is limited to its asymmetric lower envelope (the single-frame method's lower_envelope,
                    research/reflection_sep/rs_sep.py, its default settings, at half size): a reflection is a broad
                    smooth layer and stays; thin bright misalignment on edges and moving things rise above the
                    envelope and are dropped
  2. at most cmax   never more than cmax of the pixel's light (0.5: one stop)
out = master - S_capped inside the window; the master outside.

    python tools/step26d/window_cap.py comp [--workers 4 --per-call 8]
    python tools/step26d/window_cap.py real --movie tmp/step26d/dev/FoodMarket.mkv [--hybrid 0 --refl PNG]
    python tools/step26d/window_cap.py summary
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
import step26d.motion_confidence as mc  # noqa: E402

b, gc = mc.b, mc.gc
OUT = REPO / "reports" / "step26d" / "window_cap"
CACHE = REPO / "tmp" / "step26d" / "exp2b_cache"          # 26b's S at the measured frames, from Experiment 2b's runs
LUMA = np.array([0.2126, 0.7152, 0.0722], np.float32)
VERSIONS = {"v1": {"sigma": 6.0, "iters": 25, "delta_rel": 0.08, "delta_abs": 0.004, "cmax": 0.5}}


def lower_envelope(I2, iters=25, sigma=6.0, delta_rel=0.08, delta_abs=0.004):
    """research/reflection_sep/rs_sep.lower_envelope, unchanged: asymmetric smoothing per channel with luma-driven
    weights, so the fit passes through the floor of the data and follows broad smooth bumps, not thin bright
    structure."""
    Y = I2 @ LUMA
    S = cv2.GaussianBlur(I2, (0, 0), sigma)
    for _ in range(iters):
        SY = S @ LUMA
        w = (Y <= SY + delta_abs + delta_rel * SY).astype(np.float32) * 0.98 + 0.02
        w *= np.where(Y > SY, 0.25, 1.0).astype(np.float32)
        num = cv2.GaussianBlur(I2 * w[..., None], (0, 0), sigma)
        den = cv2.GaussianBlur(w, (0, 0), sigma)[..., None]
        S = num / np.maximum(den, 1e-6)
        S = np.minimum(S, cv2.GaussianBlur(I2, (0, 0), 1.0) + delta_abs)
    return S.astype(np.float32)


def capped(S: np.ndarray, master: np.ndarray, ver: str = "v1") -> np.ndarray:
    s = VERSIONS[ver]
    H, W = S.shape[:2]
    S2 = cv2.resize(S.astype(np.float32), (W // 2, H // 2), interpolation=cv2.INTER_AREA)
    env = lower_envelope(S2, s["iters"], s["sigma"], s["delta_rel"], s["delta_abs"])
    env = np.maximum(cv2.resize(env, (W, H), interpolation=cv2.INTER_CUBIC), 0)
    return np.minimum(np.minimum(S, env), s["cmax"] * master).astype(np.float32)


def lum(x):
    return np.maximum(x @ LUMA, 1e-6)


def err(o, truth, m):
    yt = np.log2(lum(truth)[m])
    return float(np.abs(np.log2(lum(o)[m]) - yt).mean())


def change(o, ref, m):
    return float(np.abs(np.log2(lum(o)[m]) - np.log2(lum(ref)[m])).mean())


# ---------------------------------------------------------------- composites (dev)


def comp_item(rid, ver="v1"):
    gc.MAPS[:] = mc.MAPS
    out = OUT / ver / "items" / f"comp_{rid}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    rec = {json.loads(l)["id"]: json.loads(l) for l in
           open(mc.MNT + "/rudra_reflection_composites_1_5/recipes.jsonl", encoding="utf-8")}[rid]
    if rec["split"] not in ("val", "train"):
        raise SystemExit("development splits only")
    L = gc.layers(rec)
    codes = [gc.to_sdr(L["base"][i] + L["spec"][i]) for i in range(L["base"].shape[0])]
    H, W = L["matte"].shape
    win = b.window_of(rec, W, H)
    S26, _ = mc.s26b(codes, win, force=True)
    rows = []
    for t in range(len(codes)):
        m, truth = b.lin_of(codes[t]), L["base"][t]
        o26, oc = m - S26[t], m - capped(S26[t], m, ver)
        row = {"t": t}
        if rec["pane"]:
            vis = (L["matte"] > 0.5) & (L["spec"][t].max(-1) > 0.02 * np.maximum(truth.max(-1), 1e-3))
            if vis.any():
                row.update(err_master=err(m, truth, vis), err_26b=err(o26, truth, vis), err_cap=err(oc, truth, vis))
        else:
            inside = b.window_mask(win, W, H) > 0.99
            row.update(change_26b=change(o26, m, inside), change_cap=change(oc, m, inside))
        rows.append(row)
    res = {"id": rid, "pane": bool(rec["pane"]), "ver": ver, "settings": VERSIONS[ver], "rows": rows}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def cmd_comp(a):
    from concurrent.futures import ProcessPoolExecutor
    ids = [json.loads(l)["id"] for l in open(mc.MNT + "/rudra_reflection_composites_1_5/recipes.jsonl",
                                             encoding="utf-8") if json.loads(l)["split"] == "val"]
    todo = [i for i in ids if not (OUT / "v1" / "items" / f"comp_{i}.json").exists()][:a.workers * a.per_call]
    with ProcessPoolExecutor(a.workers) as ex:
        for r in ex.map(comp_item, todo):
            print(" ", r["id"], flush=True)
    return 0


# ---------------------------------------------------------------- real plates and hybrids (dev)


def cmd_real(a):
    from step10_flicker import frames as movie_frames
    tag = Path(a.movie).stem + (f"_hyb{a.hybrid}" if a.hybrid is not None else "")
    out = OUT / "v1" / "items" / f"real_{tag}.json"
    if out.exists():
        return 0
    z = np.load(CACHE / f"{tag}_s26.npz")                      # 26b forced on, centred window (Experiment 2b)
    S26 = {int(k[1:]): z[k].astype(np.float32) for k in z.files}
    plate = list(movie_frames(Path(a.movie), 960))
    H, W = plate[0].shape[:2]
    inside = b.window_mask(b.CENTRE, W, H) > 0.99
    spec = matte = None
    if a.hybrid is not None:
        import step9_baselines as b9
        im = cv2.imread(a.refl, cv2.IMREAD_UNCHANGED)
        hdr = b9.decode_hdr_u16(im[..., ::-1], b9.storage_for(Path(a.refl).parent)).astype(np.float32)
        spec, info = mc.hybrid_reflection(plate, np.maximum(hdr, 0), 20261211 + a.hybrid)   # Experiment 2's seed
        matte = info["matte"]
    rows = []
    for t in sorted(S26):
        tr = b.lin_of(plate[t])
        codes_t = gc.to_sdr(tr + spec[t]) if spec is not None else plate[t]
        m = b.lin_of(codes_t)
        o26, oc = m - S26[t], m - capped(S26[t], m)
        row = {"t": t}
        if spec is None:
            row.update(change_26b=change(o26, m, inside), change_cap=change(oc, m, inside))
        else:
            vis = (matte > 0.5) & (spec[t].max(-1) > 0.02 * np.maximum(tr.max(-1), 1e-3))
            if vis.any():
                row.update(err_master=err(m, tr, vis), err_26b=err(o26, tr, vis), err_cap=err(oc, tr, vis))
            quiet = (matte > 0.5) & ~vis & inside
            if quiet.sum() > 500:
                row.update(quiet_26b=change(o26, m, quiet), quiet_cap=change(oc, m, quiet))
        rows.append(row)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps({"tag": tag, "ver": "v1", "settings": VERSIONS["v1"], "rows": rows}), encoding="utf-8")
    print(tag, {k: float(np.mean([r[k] for r in rows if k in r])) for k in rows[0] if k != "t"}, flush=True)
    return 0


def _m(v):
    v = [x for x in v if x is not None]
    return float(np.mean(v)) if v else None


def cmd_summary(a):
    d = OUT / "v1" / "items"
    summ = {"settings": VERSIONS["v1"], "real": {}, "hybrid": {}}
    comps = [json.loads(f.read_text(encoding="utf-8")) for f in sorted(d.glob("comp_*.json"))]
    if comps:
        pane = [c for c in comps if c["pane"]]
        rr = [r for c in pane for r in c["rows"] if "err_master" in r]
        em, e26, ec = (float(np.mean([r[k] for r in rr])) for k in ("err_master", "err_26b", "err_cap"))
        per = [(_m([r.get("err_cap") for r in c["rows"]]), _m([r.get("err_master") for r in c["rows"]])) for c in pane]
        per26 = [(_m([r.get("err_26b") for r in c["rows"]]), _m([r.get("err_master") for r in c["rows"]])) for c in pane]
        summ["comp"] = {"clips": len(comps), "with_pane": len(pane), "err_master": em, "err_26b": e26, "err_cap": ec,
                        "W1_ratio": ec / em, "ratio_26b": e26 / em,
                        "W1_clips_not_worse": float(np.mean([x <= y for x, y in per if x is not None])),
                        "clips_not_worse_26b": float(np.mean([x <= y for x, y in per26 if x is not None])),
                        "no_pane_change_26b": _m([r.get("change_26b") for c in comps if not c["pane"] for r in c["rows"]]),
                        "no_pane_change_cap": _m([r.get("change_cap") for c in comps if not c["pane"] for r in c["rows"]])}
    for f in sorted(d.glob("real_*.json")):
        it = json.loads(f.read_text(encoding="utf-8"))
        agg = {k: _m([r.get(k) for r in it["rows"]]) for k in it["rows"][0] if k != "t"}
        for k in ("quiet_26b", "quiet_cap", "err_master", "err_26b", "err_cap"):
            agg.setdefault(k, _m([r.get(k) for r in it["rows"]]))
        (summ["hybrid"] if "_hyb" in it["tag"] else summ["real"])[it["tag"]] = agg
    (OUT / "v1" / "summary.json").write_text(json.dumps(summ, indent=1), encoding="utf-8")
    print(json.dumps(summ, indent=1))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("comp", "real", "summary"))
    ap.add_argument("--movie")
    ap.add_argument("--hybrid", type=int)
    ap.add_argument("--refl", default="")
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--per-call", type=int, default=4)
    a = ap.parse_args(argv)
    return {"comp": cmd_comp, "real": cmd_real, "summary": cmd_summary}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
