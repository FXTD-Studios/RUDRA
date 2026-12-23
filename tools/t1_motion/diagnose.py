"""T1 diagnosis, after the scored run (reports/t1_motion/RESULTS.md section 2): per frame pair, on a few val composites,
each estimator's error inside the pane, whether H_feat found a homography, the frame distance and H_block's vectors.
Exploration on development data; it changes no registered figure.

    python tools/t1_motion/diagnose.py val_0004 val_0006 ...
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import harness as hz  # noqa: E402

mc, bh = hz.mc, hz.bh


def pairs(rid: str) -> list[dict]:
    mc.gc.MAPS[:] = mc.MAPS
    rec = {json.loads(l)["id"]: json.loads(l) for l in
           open(mc.MNT + "/rudra_reflection_composites_1_5/recipes.jsonl", encoding="utf-8")}[rid]
    assert rec["split"] == "val"
    L = mc.gc.layers(rec)
    n = L["base"].shape[0]
    codes = [mc.gc.to_sdr(L["base"][i] + L["spec"][i]) for i in range(n)]
    g = [mc.luma8(c) for c in codes]
    baseYh = [mc.half(bb @ mc.Y).astype(np.float32) for bb in L["base"]]
    pane = mc.half(L["matte"]) > 0.5
    h, w = baseYh[0].shape
    rows = []
    for t in range(n):
        for k in range(n):
            if k == t:
                continue
            Hf, _ = mc.h_feat(g[t], g[k])
            Hb, share, inl, centres, vec = bh.h_block(g[t], g[k])
            r = {"t": t, "k": k, "dist": abs(t - k), "feat_ok": Hf is not None, "block_ok": Hb is not None,
                 "block_inliers": share}
            if Hf is not None:
                r["feat"] = hz.err(baseYh[k], baseYh[t], mc.h_map(Hf, h, w), pane)
                gx, gy = mc.h_map(Hf, h, w)
                r["feat_shift_px"] = float(np.hypot(gx - np.arange(w)[None], gy - np.arange(h)[:, None]).mean())
            if Hb is not None:
                r["block"] = hz.err(baseYh[k], baseYh[t], mc.h_map(Hb, h, w), pane)
            rows.append(r)
    return rows


OUT = hz.OUT / f"diagnose_v{bh.SET['version']}"


def cached(rid: str) -> tuple[str, list[dict]]:
    p = OUT / f"{rid}.json"
    if p.exists():
        return rid, json.loads(p.read_text(encoding="utf-8"))
    rows = pairs(rid)
    OUT.mkdir(parents=True, exist_ok=True)
    p.write_text(json.dumps(rows), encoding="utf-8")
    return rid, rows


def joint(budget: float) -> int:
    """Every val composite with a pane, cached per clip: each estimator on the pairs where BOTH found a homography."""
    import time
    from concurrent.futures import ProcessPoolExecutor
    recs = [json.loads(l) for l in open(mc.MNT + "/rudra_reflection_composites_1_5/recipes.jsonl", encoding="utf-8")]
    ids = [r["id"] for r in recs if r["split"] == "val" and bool(r["pane"])]
    todo = [i for i in ids if not (OUT / f"{i}.json").exists()]
    t0 = time.time()
    if todo:
        with ProcessPoolExecutor(3) as ex:
            for rid, _ in ex.map(cached, todo):
                print(f"  {rid} ({time.time() - t0:.0f} s)", flush=True)
                if time.time() - t0 > budget:
                    ex.shutdown(cancel_futures=True)
                    print("budget reached: run again", flush=True)
                    return 3
    per_clip = []
    for rid in ids:
        rows = cached(rid)[1]
        both = [r for r in rows if r.get("feat") is not None and r.get("block") is not None]
        if both:
            per_clip.append((np.mean([r["feat"] for r in both]), np.mean([r["block"] for r in both]), len(both),
                             len(rows), sum(not r["feat_ok"] for r in rows),
                             np.mean([r["block"] for r in rows if r.get("block") is not None and not r["feat_ok"]])
                             if any(r.get("block") is not None and not r["feat_ok"] for r in rows) else None))
    f = np.array([c[0] for c in per_clip])
    b = np.array([c[1] for c in per_clip])
    extra = [c[5] for c in per_clip if c[5] is not None]
    res = {"clips": len(per_clip), "pairs_both": int(sum(c[2] for c in per_clip)),
           "pairs": int(sum(c[3] for c in per_clip)), "pairs_feat_failed": int(sum(c[4] for c in per_clip)),
           "joint_pane_H_feat": float(f.mean()), "joint_pane_H_block": float(b.mean()),
           "clips_H_block_better": int((b < f).sum()),
           "H_block_on_pairs_H_feat_refused": float(np.mean(extra)) if extra else None}
    (OUT / "joint_summary.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    print(json.dumps(res, indent=1))
    return 0


def main(argv) -> int:
    if argv and argv[0] == "--joint":
        return joint(float(argv[1]) if len(argv) > 1 else 150)
    for rid in argv:
        rid, rows = cached(rid)
        both = [r for r in rows if r.get("feat") is not None and r.get("block") is not None]
        f = np.array([r["feat"] for r in both])
        b = np.array([r["block"] for r in both])
        shift = np.array([r["feat_shift_px"] for r in both])
        near = shift <= 24
        print(f"{rid}: pairs {len(rows)}, H_feat failed {sum(not r['feat_ok'] for r in rows)}; "
              f"both found {len(both)}: H_feat {f.mean():.3f} H_block {b.mean():.3f}; "
              f"shift <= 24 px ({near.sum()}): {f[near].mean() if near.any() else float('nan'):.3f} / "
              f"{b[near].mean() if near.any() else float('nan'):.3f}; shift > 24 px ({(~near).sum()}): "
              f"{f[~near].mean() if (~near).any() else float('nan'):.3f} / "
              f"{b[~near].mean() if (~near).any() else float('nan'):.3f}; "
              f"median kept vectors {np.median([r['block_kept'] for r in rows]):.0f}, "
              f"inlier share {np.median([r['block_inliers'] for r in rows]):.2f}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
