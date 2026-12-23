"""T2 harness (reports/t2_validity/RESULTS.md): validity per observation on development data only.

    python tools/t2_validity/harness.py semi --clips dev [--settings v2] [--workers 3] [--budget 150]
    python tools/t2_validity/harness.py semi --clips score_b ...      # T2b's score set, once, after it is frozen
    python tools/t2_validity/harness.py real [--settings v2]          # the 3 dev plates, once per frozen version
    python tools/t2_validity/harness.py summary [--settings v2]

Clip sets: pilot / score (v1's halves of the moves val clips, section 0), dev (all 88 val clips, T2b's development
set), score_b (T2b's score set from the train split, section 3), dev_c (val + score_b: T2c's development set),
score_c (T2c's score set, section 7). --settings v1 / v2 reproduce v1 (f3895353477a) and T2b (97d89c42aa9a).
Pairs are t and t +- 1, t +- 2. Items are cached per clip in reports/t2_validity/items_<set>_<settings hash>/.
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO / "tools" / "t1_motion"))
sys.path.insert(0, str(REPO / "tools" / "t2_validity"))
import corner_cpp as cc  # noqa: E402
import movers as mv  # noqa: E402
import validity as va  # noqa: E402

OUT = REPO / "reports" / "t2_validity"
RADIUS = 2
DEV = REPO / "tmp" / "step26d" / "dev"
REAL = ("FoodMarket", "SquareAndTimelapse", "TunnelFlag")
REAL_EVERY = 4
KEYS = ("valid", "valid_static", "invalid", "invalid_static", "mover", "mover_static", "reg_valid", "reg_valid_static",
        "reg_invalid", "reg_invalid_static", "scene", "scene_on_mover", "pairs", "no_H", "rejected")
SETTINGS = {"v1": va.SET_V1, "v2": va.SET_B, "v3": va.SET}
GATED = {"v1": "score", "v2": "score_b", "v3": "score_c"}   # the set each version's G2 and G3 are scored on


def settings() -> dict:
    return SETTINGS[os.environ.get("RUDRA_T2_SETTINGS", "v3")]


def items_dir(name: str) -> Path:
    return OUT / f"items_{name}_{va.set_hash(settings())}"


def clip_set(name: str) -> list[dict]:
    if name in ("pilot", "score"):
        return [c for c in mv.val_clips() if mv.half_of(c["scene_id"]) == name]
    if name == "dev":
        return mv.val_clips()
    if name == "score_b":
        return mv.t2b_score_clips()
    if name == "dev_c":
        return mv.val_clips() + mv.t2b_score_clips()
    if name == "score_c":
        return mv.t2c_score_clips()
    raise ValueError(name)


def pairs(n: int, every: int = 1):
    for t in range(0, n, every):
        for k in range(max(0, t - RADIUS), min(n, t + RADIUS + 1)):
            if k != t:
                yield t, k


def item_name(clip: dict) -> str:
    return clip["clip_id"].replace(":", "_") + ".json"


def semi_item(job) -> dict:
    clip, name = job
    s = settings()
    out = items_dir(name) / item_name(clip)
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    shot = mv.build(clip)
    frames = [va.prepare(c, s) for c in shot["codes"]]
    cnt = {scope: {k: 0 for k in KEYS} for scope in ("all", "clipped")}
    secs, refine = [], []
    vt = [0, 0]
    for t, k in pairs(len(frames)):
        t0 = time.perf_counter()
        H = va.background_motion(frames[t], frames[k], s)
        cls, qx, qy, info = va.classify_ex(frames[t], frames[k], H, s)
        secs.append(time.perf_counter() - t0)
        if "refine_median_px" in info:
            refine.append((info["refine_median_px"], info["refine_p95_px"]))
        vt[0] += info.get("veto_tested", 0)
        vt[1] += info.get("veto_fired", 0)
        valid, related, Ht = mv.valid_truth(shot, t, k, H, maps=None if qx is None else (qx, qy))
        reg, _ = mv.valid_truth_registered(shot, t, k)
        h, w = valid.shape
        mx, my = va.warp_maps(Ht, h, w)
        inside = (mx >= 1) & (mx <= w - 2) & (my >= 1) & (my <= h - 2)
        clip_k = cv2.remap(frames[k].clip.astype(np.uint8), mx, my, cv2.INTER_NEAREST, borderMode=cv2.BORDER_CONSTANT,
                           borderValue=0) > 0
        clipped = frames[t].clip | (inside & clip_k)
        static, scene = cls == va.STATIC, cls == va.SCENE
        on_mover = mv.touched_half(shot["alpha"][t])
        for scope, sel in (("all", np.ones_like(valid)), ("clipped", clipped)):
            c = cnt[scope]
            for key, m in (("valid", valid & sel), ("invalid", ~valid & sel), ("mover", ~valid & related & sel),
                           ("reg_valid", reg & sel), ("reg_invalid", ~reg & sel)):
                c[key] += int(m.sum())
                c[key + "_static"] += int((m & static).sum())
            c["scene"] += int((scene & sel).sum())
            c["scene_on_mover"] += int((scene & sel & on_mover).sum())
            c["pairs"] += 1
            c["no_H"] += int(H is None)
            c["rejected"] += int(info.get("rejected", False))
    res = {"id": clip["clip_id"], "scene": clip["scene_id"], "set": name, "settings": s, "set_hash": va.set_hash(s),
           "mover": shot["mover"], "counts": cnt, "seconds_per_pair": float(np.mean(secs)),
           "refine_px": [float(np.median([r[0] for r in refine])), float(np.median([r[1] for r in refine]))]
           if refine else None, "veto_blocks": {"tested": vt[0], "fired": vt[1]}}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def real_item(name: str) -> dict:
    s = settings()
    out = items_dir("real") / f"{name}.json"
    if out.exists():
        return json.loads(out.read_text(encoding="utf-8"))
    from step10_flicker import frames as movie_frames
    from step26d import motion_confidence as mc
    codes = list(movie_frames(DEV / f"{name}.mkv", 960))
    frames = [va.prepare(c, s) for c in codes]
    keys = ("moving", "moving_static", "agree", "agree_static", "scene_on_moving", "rejected")
    cnt = {scope: {k: 0 for k in keys} for scope in ("all", "clipped")}
    secs = []
    for t, k in pairs(len(frames), REAL_EVERY):
        t0 = time.perf_counter()
        H = va.background_motion(frames[t], frames[k], s)
        cls, _, _, info = va.classify_ex(frames[t], frames[k], H, s)
        secs.append(time.perf_counter() - t0)
        H, _ = cc.h_corner(frames[t].g, frames[k].g)  # the reference is judged against T1's homography (section 0)
        if H is None:
            continue
        h, w = frames[t].g.shape
        F, Fb = mc.dis(frames[t].g, frames[k].g), mc.dis(frames[k].g, frames[t].g)
        fb = mc.fb_error(F, Fb)
        mx, my = va.warp_maps(H, h, w)                 # the reference compares with H itself, as registered
        xx, yy = np.meshgrid(np.arange(w, dtype=np.float32), np.arange(h, dtype=np.float32))
        dev = np.hypot(F[..., 0] - (mx - xx), F[..., 1] - (my - yy))
        inside = (mx >= 0) & (mx <= w - 1) & (my >= 0) & (my <= h - 1)
        reliable = inside & np.isfinite(fb) & (fb < 0.5)
        moving, agree = reliable & (dev > 1.0), reliable & (dev <= 0.25)
        static = cls == va.STATIC
        clip_k = cv2.remap(frames[k].clip.astype(np.uint8), mx, my, cv2.INTER_NEAREST) > 0
        clipped = frames[t].clip | (inside & clip_k)
        for scope, sel in (("all", np.ones((h, w), bool)), ("clipped", clipped)):
            c = cnt[scope]
            c["moving"] += int((moving & sel).sum())
            c["moving_static"] += int((moving & sel & static).sum())
            c["agree"] += int((agree & sel).sum())
            c["agree_static"] += int((agree & sel & static).sum())
            c["scene_on_moving"] += int((moving & sel & (cls == va.SCENE)).sum())
            c["rejected"] += int(info.get("rejected", False))
    res = {"id": name, "settings": s, "set_hash": va.set_hash(s), "frames": len(frames), "counts": cnt,
           "seconds_per_pair": float(np.mean(secs))}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res), encoding="utf-8")
    return res


def frozen() -> bool:
    """Score sets and the real plates run only once RESULTS.md records these settings' hash as frozen."""
    r = OUT / "RESULTS.md"
    return r.exists() and f"frozen settings {va.set_hash(settings())}" in r.read_text(encoding="utf-8")


def cmd_semi(a) -> int:
    if a.clips in ("score", "score_b", "score_c") and not frozen():
        print(f"settings {va.set_hash(settings())} are not frozen in RESULTS.md: the {a.clips} set stays closed")
        return 2
    clips = clip_set(a.clips)
    todo = [c for c in clips if not (items_dir(a.clips) / item_name(c)).exists()]
    print(f"{len(clips)} {a.clips} clips, {len(todo)} to do (settings {va.set_hash(settings())})", flush=True)
    t0 = time.time()
    with ProcessPoolExecutor(max(1, a.workers)) as ex:
        for r in ex.map(semi_item, [(c, a.clips) for c in todo]):
            c = r["counts"]["all"]
            print(f"  {r['id']}: false static {c['invalid_static'] / max(c['invalid'], 1):.4f}, coverage "
                  f"{c['valid_static'] / max(c['valid'], 1):.3f} ({time.time() - t0:.0f} s)", flush=True)
            if a.budget and time.time() - t0 > a.budget:
                print("  budget reached: run again", flush=True)
                ex.shutdown(cancel_futures=True)
                return 3
    return 0


def cmd_real(a) -> int:
    if not frozen():
        print(f"settings {va.set_hash(settings())} are not frozen in RESULTS.md: the real plates stay closed")
        return 2
    t0 = time.time()
    for name in REAL:
        if (items_dir("real") / f"{name}.json").exists():
            continue
        r = real_item(name)
        c = r["counts"]["all"]
        print(f"  {name}: static where moving {c['moving_static'] / max(c['moving'], 1):.4f} "
              f"({time.time() - t0:.0f} s)", flush=True)
        if a.budget and time.time() - t0 > a.budget:
            print("  budget reached: run again", flush=True)
            return 3
    return 0


def _share(a, b):
    return None if b == 0 else a / b


def summarise_semi(name: str) -> dict | None:
    items = [json.loads(p.read_text(encoding="utf-8")) for p in sorted(items_dir(name).glob("*.json"))]
    if not items:
        return None
    tot = {scope: {k: sum(r["counts"][scope].get(k, 0) for r in items) for k in KEYS} for scope in ("all", "clipped")}
    s = {"clips": len(items), "scenes": len({r["scene"] for r in items}),
         "seconds_per_pair": float(np.mean([r["seconds_per_pair"] for r in items])),
         "pairs_rejected": tot["all"]["rejected"], "pairs": tot["all"]["pairs"]}
    ref = [r["refine_px"] for r in items if r.get("refine_px")]
    if ref:
        s["refine_px_median_of_clips"] = [float(np.median([x[0] for x in ref])), float(np.median([x[1] for x in ref]))]
    for scope, c in tot.items():
        s[scope] = {"false_static": _share(c["invalid_static"], c["invalid"]),
                    "false_static_on_mover": _share(c["mover_static"], c["mover"]),
                    "coverage": _share(c["valid_static"], c["valid"]),
                    "as_registered_false_static": _share(c["reg_invalid_static"], c["reg_invalid"]),
                    "as_registered_coverage": _share(c["reg_valid_static"], c["reg_valid"]),
                    "scene_share_on_mover": _share(c["scene_on_mover"], c["scene"]),
                    "counts": c}
    per = [(r["counts"]["all"]["valid_static"] / max(r["counts"]["all"]["valid"], 1),
            r["counts"]["all"]["mover_static"] / max(r["counts"]["all"]["mover"], 1)) for r in items]
    s["per_clip"] = {"coverage_min": float(min(p[0] for p in per)), "coverage_median": float(np.median([p[0] for p in per])),
                     "mover_false_static_max": float(max(p[1] for p in per))}
    return s


def summarise_real() -> dict | None:
    items = [json.loads(p.read_text(encoding="utf-8")) for p in sorted(items_dir("real").glob("*.json"))]
    if not items:
        return None
    out = {}
    for r in items:
        out[r["id"]] = {scope: {"static_where_moving": _share(c["moving_static"], c["moving"]),
                                "static_where_agreeing": _share(c["agree_static"], c["agree"]),
                                "moving_px": c["moving"]} for scope, c in r["counts"].items()}
        out[r["id"]]["seconds_per_pair"] = r["seconds_per_pair"]
    return out


def cmd_summary(a) -> int:
    version = os.environ.get("RUDRA_T2_SETTINGS", "v3")
    s = {"settings": settings(), "set_hash": va.set_hash(settings())}
    for name in ("pilot", "score", "dev", "score_b", "dev_c", "score_c"):
        s[name] = summarise_semi(name)
    s["real"] = summarise_real()
    gate = {}
    gated = GATED[version]
    sc = s[gated]
    if sc and sc["clips"] == len(clip_set(gated)):
        gate["G2_false_static"] = "PASS" if sc["all"]["false_static"] <= 0.01 and \
            (sc["clipped"]["false_static"] or 0) <= 0.01 else "FAIL"
        gate["G3_coverage"] = "PASS" if sc["all"]["coverage"] >= 0.80 and (sc["clipped"]["coverage"] or 0) >= 0.50 \
            else "FAIL"
    if s["real"] and len(s["real"]) == len(REAL):
        gate["G1_real_plates"] = "PASS" if all((v["all"]["static_where_moving"] or 0) <= 0.01
                                               for v in s["real"].values()) else "FAIL"
    s["gate"] = gate or "incomplete"
    (OUT / f"summary_{va.set_hash(settings())}.json").write_text(json.dumps(s, indent=1), encoding="utf-8")
    print(json.dumps(s, indent=1))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("semi", "real", "summary"))
    ap.add_argument("--clips", choices=("pilot", "score", "dev", "score_b", "dev_c", "score_c"), default="dev_c")
    ap.add_argument("--settings", choices=("v1", "v2", "v3"), default="v3")
    ap.add_argument("--workers", type=int, default=3)
    ap.add_argument("--budget", type=float, default=150)
    a = ap.parse_args(argv)
    os.environ["RUDRA_T2_SETTINGS"] = a.settings      # the worker processes read it too
    return {"semi": cmd_semi, "real": cmd_real, "summary": cmd_summary}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
