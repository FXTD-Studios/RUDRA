#!/usr/bin/env python3
"""1.5 Step 24 (checklist row 26; configs/experiments/step24_reflection_detector_1_5.json): reflections on glass
composited onto real plates the way glass does it, so Base, the reflection S and the pane are known exactly.

    master = base + S,   S = pane(x) * r(x) * tint * blur(2^e * reflected scene)

  base       a Poly Haven camera move from rudra_1_5_mix2/moves (scene-linear BT.709, diffuse white 1.0)
  reflected  another move of the same split (another scene), drifting by its own few pixels a frame on top of its own
             camera move: a layer moving unlike the surface under it
  pane       a soft-edged quadrilateral covering 10-60 % of the frame (none on 20 % of clips: negatives)
  r(x)       Fresnel-like: 0.04 at normal incidence up to 0.25 at the grazing edge, along a random direction
  blur       0-4 px (the reflection out of focus); e: the reflected scene's exposure, -2 to +2 stops
  SDR        the master through the inverse of the app's default read (BT.1886 shoulder), 8-bit: what the
             detector sees, as the app would read it back

A clip is stored as its recipe (recipes.jsonl) plus the SDR frames and the pane matte as PNG; layers(recipe)
rebuilds base, S and the matte exactly, so nothing large is kept. Splits follow the moves (train / val / test by
scene). Seed 20261205.

    python tools/step24_glass_composites.py plan    [--train 400 --val 60 --test 60]
    python tools/step24_glass_composites.py render  --split val [--budget 160]      (resumes)
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
import time
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO))
import step9_baselines as b9  # noqa: E402
import step16_curves as sc  # noqa: E402

MOVES = "G:\\datasets\\corpora\\rudra_1_5_mix2\\moves\\video_manifest_split.jsonl"
OUT = "G:\\datasets\\corpora\\rudra_reflection_composites_1_5"
WIDTH, HEIGHT = 960, 540
SEED = 20261205
MAPS: list[tuple[str, str]] = []


def P(p: str) -> str:
    for a, b in MAPS:
        if p.startswith(a):
            p = b + p[len(a):]
    return p.replace("\\", "/") if MAPS else p


def _rng(*keys) -> np.random.Generator:
    h = hashlib.sha256(("|".join(str(k) for k in (SEED, *keys))).encode()).digest()
    return np.random.default_rng(int.from_bytes(h[:8], "little"))


def make_recipe(clip: dict, refl: dict, k: int, split: str) -> dict:
    g = _rng(split, k, clip["clip_id"])
    pane = None
    if g.random() >= 0.2:
        area = g.uniform(0.10, 0.60)
        w = np.sqrt(area * WIDTH * HEIGHT * g.uniform(0.6, 1.6))
        h = area * WIDTH * HEIGHT / w
        w, h = min(w, WIDTH * 0.95), min(h, HEIGHT * 0.95)
        cx, cy = g.uniform(w / 2, WIDTH - w / 2), g.uniform(h / 2, HEIGHT - h / 2)
        quad = [[cx - w / 2, cy - h / 2], [cx + w / 2, cy - h / 2], [cx + w / 2, cy + h / 2], [cx - w / 2, cy + h / 2]]
        quad = [[x + g.normal(0, 0.06 * w), y + g.normal(0, 0.06 * h)] for x, y in quad]   # perspective
        theta = g.uniform(0, 2 * np.pi)
        pane = {"quad": [[round(x, 2), round(y, 2)] for x, y in quad], "feather_px": round(g.uniform(0.01, 0.03) * HEIGHT, 2),
                "fresnel_dir": [round(np.cos(theta), 4), round(np.sin(theta), 4)], "r0": 0.04, "r1": 0.25,
                "tint": [round(1 + g.uniform(-0.05, 0.05), 4) for _ in range(3)],
                "blur_px": round(g.uniform(0.0, 4.0), 2), "exposure_ev": round(g.uniform(-2.0, 2.0), 2),
                "drift_px": [round(g.uniform(-8, 8), 2), round(g.uniform(-4, 4), 2)], "flip": bool(g.random() < 0.5)}
    return {"id": f"{split}_{k:04d}", "split": split, "plate": clip["clip_id"], "plate_hdr": clip["hdr_frames"],
            "reflected": refl["clip_id"] if pane else None, "reflected_hdr": refl["hdr_frames"] if pane else None,
            "pane": pane}


def cmd_plan(a) -> int:
    rows = [json.loads(l) for l in Path(P(MOVES)).read_text(encoding="utf-8").splitlines() if l.strip()]
    out = Path(P(OUT))
    out.mkdir(parents=True, exist_ok=True)
    rec_path = out / "recipes.jsonl"
    if rec_path.exists():
        sys.exit(f"{rec_path} exists: the plan is frozen")
    recipes = []
    for split, n in (("train", a.train), ("val", a.val), ("test", a.test)):
        pool = [r for r in rows if r["split"] == split]
        g = _rng("plan", split)
        order = g.permutation(len(pool))
        for k in range(n):
            clip = pool[order[k % len(pool)]]
            others = [r for r in pool if r["scene_id"] != clip["scene_id"]]
            refl = others[int(g.integers(len(others)))]
            recipes.append(make_recipe(clip, refl, k, split))
    rec_path.write_text("".join(json.dumps(r) + "\n" for r in recipes), encoding="utf-8")
    (out / "README.json").write_text(json.dumps({
        "what": "Step 24 glass composites (tools/step24_glass_composites.py)", "registration": "configs/experiments/step24_reflection_detector_1_5.json",
        "created": time.strftime("%Y-%m-%d"), "moves": MOVES, "seed": SEED, "size": [WIDTH, HEIGHT],
        "counts": {s: sum(1 for r in recipes if r["split"] == s) for s in ("train", "val", "test")},
        "negatives": sum(1 for r in recipes if not r["pane"]), "licence": "plates and reflected scenes: Poly Haven HDRIs, CC0"},
        indent=1) + "\n", encoding="utf-8")
    print(f"planned {len(recipes)} clips -> {rec_path}")
    return 0


_STORE = {}


def _hdr(path: str) -> np.ndarray:
    root = Path(P(path)).parent
    if root not in _STORE:
        _STORE[root] = b9.storage_for(root)
    im = cv2.imread(P(path), cv2.IMREAD_UNCHANGED)
    if im is None:
        raise SystemExit(f"unreadable {path}")
    lin = b9.decode_hdr_u16(im[..., ::-1], _STORE[root]).astype(np.float32)
    return np.maximum(cv2.resize(lin, (WIDTH, HEIGHT), interpolation=cv2.INTER_AREA), 0.0)


def pane_maps(pane: dict) -> tuple[np.ndarray, np.ndarray]:
    """(matte 0..1, r(x)) at WIDTH x HEIGHT."""
    m = np.zeros((HEIGHT, WIDTH), np.uint8)
    cv2.fillPoly(m, [np.round(np.asarray(pane["quad"]) * 8).astype(np.int32)], 255, lineType=cv2.LINE_AA, shift=3)
    s = max(pane["feather_px"], 0.5)
    matte = cv2.GaussianBlur(m.astype(np.float32) / 255.0, (0, 0), s)
    yy, xx = np.mgrid[0:HEIGHT, 0:WIDTH].astype(np.float32)
    d = xx * pane["fresnel_dir"][0] + yy * pane["fresnel_dir"][1]
    inside = m > 0
    lo, hi = (d[inside].min(), d[inside].max()) if inside.any() else (0.0, 1.0)
    t = np.clip((d - lo) / max(hi - lo, 1e-6), 0, 1)
    r = pane["r0"] + (pane["r1"] - pane["r0"]) * t ** 3       # Schlick-like rise to the grazing edge
    return matte, r


def layers(recipe: dict) -> dict:
    """base, S (9 x H x W x 3, scene-linear BT.709, white 1.0) and the pane matte (H x W)."""
    base = np.stack([_hdr(p) for p in recipe["plate_hdr"]])
    pane = recipe["pane"]
    if not pane:
        return {"base": base, "spec": np.zeros_like(base), "matte": np.zeros((HEIGHT, WIDTH), np.float32)}
    matte, r = pane_maps(pane)
    gain = (matte * r)[..., None] * np.asarray(pane["tint"], np.float32) * np.float32(2.0 ** pane["exposure_ev"])
    spec = []
    for i, p in enumerate(recipe["reflected_hdr"]):
        f = _hdr(p)
        if pane["flip"]:
            f = f[:, ::-1]
        M = np.float32([[1, 0, pane["drift_px"][0] * i], [0, 1, pane["drift_px"][1] * i]])
        f = cv2.warpAffine(f, M, (WIDTH, HEIGHT), flags=cv2.INTER_LINEAR, borderMode=cv2.BORDER_REFLECT)
        if pane["blur_px"] > 0.05:
            f = cv2.GaussianBlur(f, (0, 0), pane["blur_px"])
        spec.append(f * gain)
    return {"base": base, "spec": np.stack(spec).astype(np.float32), "matte": matte}


_TABLE = None


def to_sdr(master: np.ndarray) -> np.ndarray:
    """Scene-linear (white 1.0) to 8-bit codes through the inverse of the app's default read (BT.1886 shoulder)."""
    global _TABLE
    if _TABLE is None:
        c = np.linspace(0, 1, 4096, dtype=np.float32)
        lin = sc.invert(np.repeat(c[:, None], 3, 1)[None], {"curve": "shoulder", "param": None, "oetf": "bt1886"})[0, :, 0]
        _TABLE = (np.maximum.accumulate(lin.astype(np.float64)), c.astype(np.float64))
    lin, c = _TABLE
    codes = np.interp(np.clip(master, 0, lin[-1]), lin, c)
    return np.clip(np.round(codes * 255.0), 0, 255).astype(np.uint8)


def cmd_render(a) -> int:
    out = Path(P(OUT))
    recipes = [json.loads(l) for l in (out / "recipes.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
    t0 = time.time()
    todo = [r for r in recipes if r["split"] == a.split]
    k_, n_ = (int(v) for v in a.shard.split("/"))
    todo = [r for i, r in enumerate(todo) if i % n_ == k_]
    done = 0
    for r in todo:
        d = out / r["split"] / r["id"]
        if (d / "done.json").exists():
            done += 1
            continue
        if a.budget and time.time() - t0 > a.budget:
            print(f"{done} of {len(todo)} done: run again", flush=True)
            return 3
        L = layers(r)
        d.mkdir(parents=True, exist_ok=True)
        for i in range(L["base"].shape[0]):
            cv2.imwrite(str(d / f"sdr_{i:02d}.png"), to_sdr(L["base"][i] + L["spec"][i])[..., ::-1])
        cv2.imwrite(str(d / "pane.png"), np.round(L["matte"] * 255).astype(np.uint8))
        share = float(((L["spec"].max(-1) > 0.02 * np.maximum(L["base"].max(-1), 1e-3)) & (L["matte"] > 0.5)[None]).mean())
        (d / "done.json").write_text(json.dumps({"id": r["id"], "frames": int(L["base"].shape[0]),
                                                 "pane_share": float((L["matte"] > 0.5).mean()), "visible_share": share}))
        done += 1
    print(f"all {done} {a.split} clips rendered", flush=True)
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("plan", "render"))
    ap.add_argument("--split", default="val", choices=("train", "val", "test"))
    ap.add_argument("--train", type=int, default=400)
    ap.add_argument("--val", type=int, default=60)
    ap.add_argument("--test", type=int, default=60)
    ap.add_argument("--budget", type=float, default=0.0)
    ap.add_argument("--shard", default="0/1", help="render: k/n, a worker of n")
    ap.add_argument("--path-map", action="append", default=[])
    a = ap.parse_args(argv)
    MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    return {"plan": cmd_plan, "render": cmd_render}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
