"""T1e's mover check (reports/t1_motion/RESULTS.md, section 14): how far T1d's and T1e's homographies are from the
true background motion on the HDRI camera moves with T2's movers pasted in.

    python tools/t1_motion/movers_check.py run --clips dev [--workers 3] [--budget 150]    # the 88 val clips
    python tools/t1_motion/movers_check.py run --clips score ...                           # once, when frozen
    python tools/t1_motion/movers_check.py summary --clips dev [--support-low X]

A pair's miss is the 95th percentile, over the half-size frame's pixels, of the distance between where H and the true
motion put them.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "t1_motion"))
sys.path.insert(0, str(REPO / "tools" / "t2_validity"))
import corner_cpp as cc  # noqa: E402
import harden as hd  # noqa: E402
import movers as mv  # noqa: E402
import validity as va  # noqa: E402

OUT = REPO / "reports" / "t1_motion"
RESULTS = OUT / "RESULTS.md"


def t1e_score_clips() -> list[dict]:
    """24 train scenes by sha256("t1e-score:" + scene), leaving out T2b's 24; both clips of each."""
    train = mv.split_clips("train")
    t2b = {c["scene_id"] for c in mv.t2b_score_clips()}
    scenes = sorted({r["scene_id"] for r in train} - t2b,
                    key=lambda sc: hashlib.sha256(f"t1e-score:{sc}".encode()).hexdigest())
    pick = set(scenes[:24])
    return [r for r in train if r["scene_id"] in pick]


def clip_set(name: str) -> list[dict]:
    return mv.val_clips() if name == "dev" else t1e_score_clips()


def items_dir(name: str) -> Path:
    return OUT / f"items_t1e_movers_{name}_{hd.set_hash()}"


def miss(H, Ht, w=480, h=270) -> float | None:
    if H is None:
        return None
    mx, my = va.warp_maps(H, h, w)
    X, Y = va.warp_maps(Ht, h, w)
    return float(np.percentile(np.hypot(mx - X, my - Y), 95))


def item(job) -> dict:
    clip, name = job
    out = items_dir(name) / (clip["clip_id"].replace(":", "_") + ".json")
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    shot = mv.build(clip)
    g = [va.luma8_half(c) for c in shot["codes"]]
    rows = []
    for t in range(len(g)):
        for k in range(max(0, t - 2), min(len(g), t + 3)):
            if k == t:
                continue
            Ht = mv.h_true(shot["poses"][t], shot["poses"][k], 480, 270)
            t0 = time.perf_counter()
            Hd, _ = cc.h_corner(g[t], g[k])
            sd = time.perf_counter() - t0
            m = hd.matches(g[t], g[k])
            sup_d = 0.0
            if m is not None and len(m[0]) >= 12:
                Hr, mask = cc.ransac(*m)
                if Hr is not None:
                    sup_d = hd.support(m[0][mask], 480, 270)
            t0 = time.perf_counter()
            He, info = hd.h_corner_e(g[t], g[k])
            se = time.perf_counter() - t0
            rows.append({"t": t, "k": k, "miss_d": miss(Hd, Ht), "miss_e": miss(He, Ht), "support_d": sup_d,
                         "support_e": info["support"], "split": info["split"], "sec_d": sd, "sec_e": se})
    res = {"id": clip["clip_id"], "scene": clip["scene_id"], "set": name, "settings": hd.SET_E,
           "hash": hd.set_hash(), "pairs": rows}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def frozen() -> bool:
    return RESULTS.exists() and f"T1e frozen settings {hd.set_hash()}" in RESULTS.read_text(encoding="utf-8")


def cmd_run(a) -> int:
    if a.clips == "score" and not frozen():
        print(f"T1e settings {hd.set_hash()} are not frozen in RESULTS.md: the score set stays closed")
        return 2
    clips = clip_set(a.clips)
    todo = [c for c in clips if not (items_dir(a.clips) / (c["clip_id"].replace(":", "_") + ".json")).exists()]
    print(f"{len(clips)} {a.clips} clips, {len(todo)} to do (T1e {hd.set_hash()})", flush=True)
    t0 = time.time()
    with ProcessPoolExecutor(max(1, a.workers)) as ex:
        for r in ex.map(item, [(c, a.clips) for c in todo]):
            print(f"  {r['id']} ({time.time() - t0:.0f} s)", flush=True)
            if a.budget and time.time() - t0 > a.budget:
                print("  budget reached: run again", flush=True)
                ex.shutdown(cancel_futures=True)
                return 3
    return 0


def summarise(name: str, support_low: float) -> dict:
    rows = [p for f in sorted(items_dir(name).glob("*.json")) for p in json.loads(f.read_text(encoding="utf-8"))["pairs"]]
    out = {"pairs": len(rows), "support_low": support_low}
    for v in ("d", "e"):
        ms = np.array([np.inf if r[f"miss_{v}"] is None else r[f"miss_{v}"] for r in rows])
        sp = np.array([r[f"support_{v}"] for r in rows])
        low = sp < support_low
        out[v] = {"miss_over_1px": float(np.mean(ms > 1)),
                  "G_M1_unflagged_miss_over_1px": float(np.mean((ms > 1) & ~low)),
                  "G_M2_flagged_miss_under_0_5px": float(np.mean((ms < 0.5) & low)),
                  "median_miss": float(np.median(ms[np.isfinite(ms)])),
                  "seconds_per_pair": float(np.mean([r[f"sec_{v}"] for r in rows]))}
    out["splits"] = int(sum(r["split"] for r in rows))
    if name == "score":
        e = out["e"]
        out["gate"] = {"G_M1": "PASS" if e["G_M1_unflagged_miss_over_1px"] <= 0.02 else "FAIL",
                       "G_M2": "PASS" if e["G_M2_flagged_miss_under_0_5px"] <= 0.10 else "FAIL"}
    return out


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("run", "summary"))
    ap.add_argument("--clips", choices=("dev", "score"), default="dev")
    ap.add_argument("--workers", type=int, default=3)
    ap.add_argument("--budget", type=float, default=150)
    ap.add_argument("--support-low", type=float, default=hd.SET_E["support_low"])
    a = ap.parse_args(argv)
    if a.cmd == "run":
        return cmd_run(a)
    s = summarise(a.clips, a.support_low)
    print(json.dumps(s, indent=1))
    if a.clips == "score":
        (OUT / f"summary_t1e_movers_{hd.set_hash()}.json").write_text(json.dumps(s, indent=1), encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
