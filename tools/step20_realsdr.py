#!/usr/bin/env python3
"""1.5 checklist row 18 (docs/PLAN_1_5.md Step 20): a held-out test set of REAL SDR, Netflix's own SDR (the Dolby Vision
trim pass, BT.709 10-bit) beside its HDR master, not SDR that RUDRA rendered through a known curve.

Source: G:/datasets/corpora/rudra_netflix_realsdr_20261001 (pipeline/fetch_netflix_pairs.py, aom_test_materials,
CC BY 4.0). Its SDR PNGs are the video decoded through the inverse BT.709 OETF, in BT.2020, sRGB-encoded; this undoes
that (sRGB decode -> BT.2020 to BT.709 -> BT.709 OETF) to get back the video codes the app would read. Test titles:
Meridian (the corpus's test split) and Sol Levante (no RUDRA model has trained on these pairs; from now on they are
held out: Step 22 must not train on Sol Levante). Cosmos is left out (Step 19 trains on Cosmos).

  freeze   configs/compare_set_realsdr_1_5.json: the manifest's SHA-256 and every frame's id, path and source CRC
  score    every Source menu entry as the app reads a movie's codes, scored with Step 9-17's scorer
           (tools/step16_source_curve.score_pred: luminance PU21-PSNR at -3 / +3 EV after one mid-tone exposure fit)
  report   reports/step20/realsdr.md / .json: per title and overall, gains against the default (BT.1886 shoulder),
           95 % interval by bootstrap over shots

    python tools/step20_realsdr.py freeze|score|report [--path-map G:\\=/mnt/g/] [--budget 160]
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
import time
from collections import defaultdict
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO))
import step9_baselines as b9  # noqa: E402
import step10_baselines as s10  # noqa: E402
import step16_curves as sc  # noqa: E402
import step16_source_curve as s16  # noqa: E402
import step20_menu_curves as mc  # noqa: E402

CORPUS = "G:\\datasets\\corpora\\rudra_netflix_realsdr_20261001"
SETS = {"aom": REPO / "configs" / "compare_set_realsdr_1_5.json",
        "meridian": REPO / "configs" / "compare_set_realsdr_meridian_1_5.json",
        "dev": REPO / "configs" / "compare_set_realsdr_dev_1_5.json"}
SET_TITLES = {"aom": ("Meridian", "Sol Levante"), "dev": ("Nocturne", "Sparks", "Cosmos Laundromat")}
SET_STRIDE = {"aom": 1, "dev": 3}   # dev: every 3rd frame of each shot (row 24a's development set)
SET = SETS["aom"]
OUT = REPO / "reports" / "step20"
CACHE = OUT / "realsdr_rows.jsonl"
STEM = "realsdr"
TITLES = ("Meridian", "Sol Levante")
STRIDE = 1
WIDTH = 960
EVS = ("pu_-3ev", "pu_+3ev")
M2020_709 = np.linalg.inv(s10.M709_2020.astype(np.float64)).astype(np.float32)
# The Source menu as the app reads a movie's own codes (core/source_curve.cpp): the BT.1886 family and ACES 2 read
# them as video codes; the others through the sRGB decode, at the app's own parameters.
MENU = {
    "bt1886_shoulder": ("fn", "shoulder"),
    "bt1886": ("fn", "bt1886"),
    "aces2_sdr": ("table", "aces2_sdr"),
    "aces": ("table", "app_aces"),
    "hable": ("cand", "hable:11.2:srgb"),
    "reinhard": ("cand", "reinhard:11.2:srgb"),
    "agx": ("cand", "agx:1:srgb"),
    "camera_log": ("cand", "camera_log:1:srgb"),
    "clip": ("cand", "clip:srgb"),
}


def P(p: str) -> str:
    return s16.P(p)


def video_codes(sdr_png: np.ndarray) -> np.ndarray:
    """The corpus's canonical sRGB-in-BT.2020 PNG (float 0..1) back to the BT.709 video codes the app would read."""
    v = np.clip(sdr_png, 0.0, 1.0)
    lin2020 = np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4).astype(np.float32)
    lin709 = np.clip(lin2020 @ M2020_709.T, 0.0, 1.0)
    return np.where(lin709 < 0.018, 4.5 * lin709, 1.099 * np.power(lin709, 0.45) - 0.099).astype(np.float32)


def predict(codes: np.ndarray, how: tuple) -> np.ndarray:
    kind, what = how
    if kind == "fn":
        return sc.invert(codes, {"curve": what, "param": None, "oetf": "bt1886"})
    if kind == "table":
        if what == "app_aces":
            # the menu's ACES reads the sRGB decode of the code (as step20_menu_curves.app_aces_log2 at the knots)
            t = mc.app_aces_log2()
        else:
            t = np.asarray(json.loads((REPO / "configs" / "source_menu_tables_1_5.json").read_text())["tables"][what])
        return np.exp2(np.interp(np.clip(codes, 0, 1) * 255.0, np.arange(256), t)).astype(np.float32)
    return sc.invert(codes, sc.parse_candidate(what))


def _storage_root(hdr_png: str) -> Path:
    d = Path(P(hdr_png)).parent
    while d != d.parent and not (d / "_ingest_config.json").exists():
        d = d.parent
    return d


def read(it: dict):
    sdr = cv2.imread(P(it["sdr_path"]), cv2.IMREAD_UNCHANGED)
    hdr = cv2.imread(P(it["hdr_path"]), cv2.IMREAD_UNCHANGED)
    if sdr is None or hdr is None:
        return None
    h, w = sdr.shape[:2]
    size = (WIDTH, max(1, round(h * WIDTH / w)))
    scale = 65535.0 if sdr.dtype == np.uint16 else 255.0
    png = cv2.resize(sdr[..., ::-1].astype(np.float32) / scale, size, interpolation=cv2.INTER_AREA)
    lin = b9.decode_hdr_u16(hdr[..., ::-1], b9.storage_for(_storage_root(it["hdr_path"]))).astype(np.float32)
    lin = cv2.resize(lin, size, interpolation=cv2.INTER_AREA)
    codes = png if it.get("sdr_kind") == "codes8" else video_codes(png)   # the encode's frames are video codes already
    return codes, np.maximum(lin, 0.0) * 203.0          # truth: BT.2020 nits


def cmd_freeze(a) -> int:
    man = Path(P(CORPUS + "\\manifest.jsonl"))
    raw = man.read_bytes()
    rows = [json.loads(l) for l in raw.decode("utf-8").splitlines() if l.strip()]
    items = [{k: r[k] for k in ("asset_id", "title", "shot", "frame_index", "sdr_path", "hdr_path", "sdr_member_crc32",
                                "hdr_member_crc32")} for r in rows if r["title"] in TITLES and not r.get("excluded")]
    if STRIDE > 1:
        seen = defaultdict(int)
        keep = []
        for i in items:
            k = (i["title"], i["shot"])
            if seen[k] % STRIDE == 0:
                keep.append(i)
            seen[k] += 1
        items = keep
    if SET.exists():
        old = json.loads(SET.read_text(encoding="utf-8"))
        if old["manifest_sha256"] != hashlib.sha256(raw).hexdigest() or [i["asset_id"] for i in old["items"]] != [i["asset_id"] for i in items]:
            sys.exit(f"{SET.name} is frozen and the corpus differs now: stop and look into it before going on")
        print(f"already frozen: {len(items)} frames")
        return 0
    SET.write_text(json.dumps({
        "name": "compare_set_realsdr_1_5", "created": time.strftime("%Y-%m-%d"),
        "purpose": ("development set for row 24a (the default Source): titles never scored for that question"
                    if a.set == "dev" else "held-out REAL SDR (Netflix's Dolby Vision trim pass) against its HDR master: 1.5 Step 20 (checklist row 18)"),
        "corpus": CORPUS, "manifest_sha256": hashlib.sha256(raw).hexdigest(), "titles": list(TITLES),
        "rule": ("chooses row 24a's default Source; Nocturne and Sparks stay training titles" if a.set == "dev" else
                 "never used to train or to choose a rule, a threshold or a model; Step 22 and later steps must not train on Sol Levante or Meridian"),
        "stride": STRIDE,
        "counts": {t: {"frames": sum(1 for i in items if i["title"] == t), "shots": len({i["shot"] for i in items if i["title"] == t})} for t in TITLES},
        "items": items}, indent=1) + "\n", encoding="utf-8")
    print(f"frozen {len(items)} frames -> {SET}")
    return 0


def _caches():
    return [CACHE] + sorted(OUT.glob(f"{STEM}_rows_s*.jsonl"))


def cmd_score(a) -> int:
    items = json.loads(SET.read_text(encoding="utf-8"))["items"]
    OUT.mkdir(parents=True, exist_ok=True)
    done = {json.loads(l)["asset_id"] for c in _caches() if c.exists() for l in c.read_text().splitlines() if l.strip()}
    cache = CACHE
    if a.shard:
        k, n = (int(v) for v in a.shard.split("/"))
        items = [it for i, it in enumerate(items) if i % n == k]
        cache = OUT / f"{STEM}_rows_s{k}of{n}.jsonl"
    t0 = time.time()
    with cache.open("a", encoding="utf-8") as f:
        for it in items:
            if it["asset_id"] in done:
                continue
            if a.budget and time.time() - t0 > a.budget:
                print(f"left: {len(items) - len(done)}; run again", flush=True)
                return 3
            row = {"asset_id": it["asset_id"], "title": it["title"], "shot": f"{it['title']}:{it['shot']}"}
            fr = read(it)
            if fr is None:
                row["error"] = "unreadable"
            else:
                codes, true = fr
                row["clipped_share"] = round(float((codes.max(-1) >= 250 / 255).mean()), 5)
                row["methods"] = {k: r for k, how in MENU.items() if (r := s16.score_pred(predict(codes, how), codes, true))}
            f.write(json.dumps(row) + "\n")
            f.flush()
            done.add(it["asset_id"])
    print(f"all {len(done)} frames scored", flush=True)
    return 0


def _boot(rows, a_: str, b_: str, ev: str):
    diffs = defaultdict(list)
    for r in rows:
        m = r.get("methods", {})
        if a_ in m and b_ in m:
            diffs[r["shot"]].append(m[b_][ev] - m[a_][ev])
    if len(diffs) < 3:
        return None
    mean, lo, hi = s10.cluster_bootstrap(diffs, seed=20261205)
    return {"gain": round(mean, 3), "ci95": [round(lo, 3), round(hi, 3)], "shots": len(diffs),
            "frames": sum(len(v) for v in diffs.values())}


def cmd_report(a) -> int:
    rows = [json.loads(l) for c in _caches() if c.exists() for l in c.read_text().splitlines() if l.strip()]
    ok = [r for r in rows if "methods" in r]
    res = {"frames": len(ok), "errors": len(rows) - len(ok), "sets": {}}
    fmt = lambda b: "n/a" if not b else f"{b['gain']:+.2f} [{b['ci95'][0]:+.2f}, {b['ci95'][1]:+.2f}]"
    L = ["# Row 18: the Source menu on REAL SDR (Netflix's Dolby Vision trim pass) against its HDR master", "",
         "Held out (configs/compare_set_realsdr_1_5.json). Scorer as Steps 9-17: luminance PU21-PSNR after one mid-tone "
         "exposure fit. Gains against the 1.5 default (BT.1886 shoulder), 95 % interval by bootstrap over shots. Each "
         "entry reads the SDR's video codes as the app does.", ""]
    titles = sorted({r["title"] for r in ok})
    for name, rs in (("all", ok), *((t, [r for r in ok if r["title"] == t]) for t in (titles if len(titles) > 1 else []))):
        if not rs:
            continue
        mean = {k: {ev: round(float(np.mean([r["methods"][k][ev] for r in rs if k in r["methods"]])), 2) for ev in EVS}
                for k in MENU}
        gains = {k: {ev: _boot(rs, "bt1886_shoulder", k, ev) for ev in EVS} for k in MENU if k != "bt1886_shoulder"}
        res["sets"][name] = {"frames": len(rs), "shots": len({r["shot"] for r in rs}), "mean": mean, "vs_shoulder": gains}
        L += [f"## {name}: {len(rs)} frames, {len({r['shot'] for r in rs})} shots", "",
              "| Source | mean -3 / +3 EV | against the shoulder -3 EV | +3 EV |", "|---|---|---|---|",
              f"| bt1886_shoulder (default) | {mean['bt1886_shoulder']['pu_-3ev']:.2f} / {mean['bt1886_shoulder']['pu_+3ev']:.2f} | | |"]
        for k in sorted(gains, key=lambda k: -(gains[k]["pu_-3ev"] or {"gain": -99})["gain"]):
            L.append(f"| {k} | {mean[k]['pu_-3ev']:.2f} / {mean[k]['pu_+3ev']:.2f} | {fmt(gains[k]['pu_-3ev'])} | {fmt(gains[k]['pu_+3ev'])} |")
        L.append("")
    (OUT / f"{STEM}.json").write_text(json.dumps(res, indent=1))
    (OUT / f"{STEM}.md").write_text("\n".join(L) + "\n")
    print("\n".join(L))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("freeze", "score", "report"))
    ap.add_argument("--path-map", action="append", default=[])
    ap.add_argument("--budget", type=float, default=0.0)
    ap.add_argument("--shard", default=None, help="score: k/n, a worker of n (its own cache file)")
    ap.add_argument("--set", choices=tuple(SETS), default="aom", help="aom: the aom pairs; meridian: every Meridian shot (encode); dev: row 24a's development titles")
    a = ap.parse_args(argv)
    global SET, CACHE, STEM, TITLES, STRIDE
    SET = SETS[a.set]
    STEM = {"aom": "realsdr", "meridian": "realsdr_meridian", "dev": "realsdr_dev"}[a.set]
    TITLES = SET_TITLES.get(a.set, TITLES)
    STRIDE = SET_STRIDE.get(a.set, 1)
    CACHE = OUT / f"{STEM}_rows.jsonl"
    s16.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    return {"freeze": cmd_freeze, "score": cmd_score, "report": cmd_report}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
