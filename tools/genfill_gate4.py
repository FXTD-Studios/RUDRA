#!/usr/bin/env python3
"""1.5 Step 11, AI fill v6 gate part (4): closer to the held-out truth than no fill (configs/experiments/
step11_ai_fill_v6_1_5.json, amendment_2026_12_01_gate4, registered before any v6 result).

    python tools/genfill_gate4.py --lora <rudra_genfill.safetensors> --out reports/genfill_gate4_<name>
        [--steps 8 --solver euler --preroll 8 --fast-low]          # v6 as gated
        [--steps 20 --solver unipc]                                # v5 as 1.5 ships it (the reference)

On the Step 10 frozen frames (configs/compare_set_step10.json) with clipped pixels, scored as Step 10 scored them
(tools/step10_baselines.py: 960 wide, HDR truth in BT.2020 nits, one exposure fitted on the mid-tones):

  source   the frame's 8-bit SDR codes at 960 wide. Meridian (gated): the frame repeated 9 times (the frozen set
           holds every 30th frame, so it has no neighbours; Step 10 scored Meridian the same way). Moves (reported):
           the frame's own 9-frame clip.
  master   the 1.5 analytic route without the fill: BT.1886 with the shoulder above code 165
           (step10_baselines.analytic, the 1.5 default), in ACEScg, white 1.0 = 203 nits.
  filled   rudra.genfill.run.fill_master on that master with the arguments the app sends with AI fill v5 on the
           analytic route (native/app/genfill_job.cpp genfill_arguments, s.v5) and the step settings given here.
Measured on the scored frame (the middle of the 9), inside the clipped region (source max code >= 250 at 960 wide;
a frame is scored when its region has at least 200 pixels, decided from the codes before any fill): luminance
PU21-PSNR at -3 EV (gated), 0 and +3 EV (reported), after the master's mid-tone exposure fit (the fill leaves the
mid-tones alone, so one fit serves both). Gate: Meridian only, the fill minus the master in PU21-PSNR at -3 EV,
mean over frames with a 95 % interval by bootstrap over shots (step10_baselines.cluster_bootstrap); pass when the
interval's lower end is above 0.

Resumable: each scored frame is a line in <out>/rows.jsonl; a re-run skips them. --budget stops after that many
minutes (run again to go on). Work folders are removed once their frame is scored (--keep-work keeps them).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import sys
import time
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))
import step10_baselines as s10  # noqa: E402
import step9_baselines as b9  # noqa: E402

FRAMES = 9                   # the clip each frozen frame is filled in; the scored frame is its middle
MID = FRAMES // 2
REGION_CODE = 250            # "clipped": source max code at or over this, at the scoring size
MIN_REGION_PX = 200
EVS = (-3.0, 0.0, 3.0)
GATED_EV = -3.0
AP1_FROM_2020 = np.linalg.inv(s10.AP1_2020).astype(np.float32)
# native/app/genfill_job.cpp genfill_arguments, the re-render route with s.v5 (1.3.0 to 1.5), analytic route
# 1.5 Step 17 (configs/experiments/step17_fill_detail_on_master_1_5.json): the finish's three changes, fixed there
STEP17 = dict(level_master=True, from_code=250, full_code=255)
APP_V5 = dict(condition="bt1886", tau_high=240, tau_low=-1, feather=8, seed=0, hue="source", colour=0.3, level=3.3,
              smooth=0.8, dip=0.3, independent=True, calm=0.9, full_last=True, hold_clipped="thin", blend_still=0.95,
              hold_calm=0.95, settle_alpha=0.25, fallback="none", window=33, overlap=8, max_area=832 * 480)


def sha(p) -> str:
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def codes_u8(path: str, size) -> np.ndarray:
    im = cv2.imread(b9.remap(path, s10.MAPS), cv2.IMREAD_COLOR)
    if im is None:
        raise FileNotFoundError(path)
    return np.rint(cv2.resize(im[..., ::-1].astype(np.float32), size, interpolation=cv2.INTER_AREA)).clip(0, 255).astype(np.uint8)


_MOVES: dict = {}


def clip_of(it, size) -> tuple[list[np.ndarray], int]:
    """The 9 frames the scored frame is filled in, as 8-bit codes, and its index among them."""
    if it["kind"] == "meridian":
        c = codes_u8(it["sdr_path"], size)
        return [c] * FRAMES, MID
    if not _MOVES:
        man = Path(b9.remap(json.loads(s10.SET.read_text(encoding="utf-8"))["inputs"]["moves_video_manifest"], s10.MAPS))
        for line in man.read_text(encoding="utf-8").splitlines():
            if line.strip():
                c = json.loads(line)
                _MOVES[c["clip_id"]] = c["sdr_frames"]
    paths = _MOVES[it["shot"]]
    k = int(it["frame"])
    lo = max(0, min(k - MID, len(paths) - FRAMES))
    sel = paths[lo:lo + FRAMES]
    return [codes_u8(p, size) for p in sel], k - lo


def master_ap1(codes: np.ndarray) -> np.ndarray:
    """The 1.5 analytic master (BT.1886 and the shoulder), ACEScg, white 1.0 = 203 nits."""
    return (s10.analytic(codes.astype(np.float32) / 255.0, True) / 203.0) @ AP1_FROM_2020.T


def nits(ap1: np.ndarray) -> np.ndarray:
    return np.maximum(ap1 @ s10.AP1_2020.T, 0.0) * 203.0


def region_scores(pred_y, true_y, region) -> dict:
    p, t = pred_y[region], true_y[region]
    out = {f"pu_{ev:+.0f}ev": b9.pu_psnr(p * 2 ** ev, t * 2 ** ev) for ev in EVS}
    ok = (p > 0) & (t > 0)
    out["level_stops"] = float(np.median(np.log2(p[ok])) - np.median(np.log2(t[ok]))) if ok.any() else None
    return out


def selection(items_) -> list[dict]:
    """The frames scored: region >= MIN_REGION_PX at the scoring size. From the codes alone, before any fill."""
    keep = []
    for it in items_:
        r = s10.read(it)
        if r is None:
            continue
        codes = r[0]
        n = int(((np.rint(codes * 255.0)).max(-1) >= REGION_CODE).sum())
        if n >= MIN_REGION_PX:
            keep.append({**it, "region_px": n})
    return keep


def write_master(folder: Path, frames_ap1):
    """An ACEScg master folder, as tools/evaluate_genfill.write_master_folder writes one for the fill."""
    import OpenEXR
    folder.mkdir(parents=True)
    ap1 = (0.713, 0.293, 0.165, 0.830, 0.128, 0.044, 0.32168, 0.33767)
    for i, img in enumerate(frames_ap1):
        ch = {c: np.ascontiguousarray(img[..., j], np.float32) for j, c in enumerate("RGB")}
        ch["rudra.reconstructed"] = np.zeros(img.shape[:2], np.float32)
        OpenEXR.File({"compression": OpenEXR.NO_COMPRESSION, "type": OpenEXR.scanlineimage, "chromaticities": ap1},
                     ch).write(str(folder / f"clip.{1001 + i:06d}.exr"))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--lora", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--base", default=r"G:\datasets\models\Wan2.1-VACE-1.3B-diffusers")
    ap.add_argument("--steps", type=int, default=8)
    ap.add_argument("--solver", choices=("unipc", "euler"), default="euler")
    ap.add_argument("--preroll", type=int, default=8)
    ap.add_argument("--fast-low", action="store_true")
    ap.add_argument("--kinds", default="meridian,moves")
    ap.add_argument("--budget", type=float, default=0, help="minutes; 0 = until done")
    ap.add_argument("--keep-work", action="store_true")
    ap.add_argument("--device", default="cuda")
    ap.add_argument("--path-map", action="append", default=[], help="FROM=TO for the set's paths (as step10_baselines)")
    ap.add_argument("--report-only", action="store_true", help="only (re)write report.json from rows.jsonl")
    ap.add_argument("--work", default="", help="where each frame's work folder goes (default <out>/work); a big disk")
    ap.add_argument("--step17", action="store_true",
                    help="1.5 Step 17 (configs/experiments/step17_fill_detail_on_master_1_5.json): the v5 finish with the "
                         "detail on the master's own level, crossfaded in from code 250 to 255")
    ap.add_argument("--against", default="",
                    help="with --step17: the v5 reference's rows.jsonl (gate part B: Step 17 minus v5, paired by frame)")
    a = ap.parse_args(argv)
    s10.MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    rows_path = out / "rows.jsonl"
    run_id = {"lora": a.lora, "lora_sha256": sha(a.lora), "steps": a.steps, "solver": a.solver, "preroll": a.preroll,
              "fast_low": a.fast_low, "step17": STEP17 if a.step17 else None, "app_v5": APP_V5, "region_code": REGION_CODE, "min_region_px": MIN_REGION_PX,
              "frames": FRAMES, "evs": EVS, "gated_ev": GATED_EV, "set_sha256": sha(s10.SET),
              "tool_sha256": sha(__file__)}
    run_id = json.loads(json.dumps(run_id))          # as run.json holds it (tuples are lists there)
    idf = out / "run.json"
    if idf.exists():
        old = json.loads(idf.read_text())
        if {k: old.get(k) for k in run_id if k != "tool_sha256"} != {k: v for k, v in run_id.items() if k != "tool_sha256"}:
            raise SystemExit(f"{out} holds another run (run.json differs): use a new --out")
    else:
        idf.write_text(json.dumps(run_id, indent=1))
    kinds = set(a.kinds.split(","))
    sel_path = out / "selection.json"
    if sel_path.exists():
        sel = json.loads(sel_path.read_text())
    else:
        sel = selection([it for it in s10.items() if it["kind"] in kinds])
        sel_path.write_text(json.dumps(sel, indent=1))
    print(json.dumps({"scored_frames": len(sel), "meridian": sum(x["kind"] == "meridian" for x in sel),
                      "moves": sum(x["kind"] == "moves" for x in sel)}), flush=True)
    done = {json.loads(l)["asset_id"] for l in rows_path.read_text().splitlines() if l.strip()} if rows_path.exists() else set()
    todo = [it for it in sel if it["asset_id"] not in done and it["kind"] in kinds]   # --kinds also on a kept selection
    if todo and not a.report_only:
        import torch
        from rudra.aces_view import ACES2View
        from rudra.genfill.masks import MaskSettings
        from rudra.genfill.model import FillSettings, WanFill
        from rudra.genfill.run import Rerender, fill_master, read_frame
        dev = a.device if (a.device != "cuda" or torch.cuda.is_available()) else "cpu"
        model = WanFill.load(a.base, a.lora, device=dev, prompt_cache=Path(a.lora).parent / "prompt_cache", text_device="cpu")
        view = ACES2View(threads=8)
        s = FillSettings(steps=a.steps, seed=APP_V5["seed"], solver=a.solver)
        ms = MaskSettings(tau_high=APP_V5["tau_high"], tau_low=APP_V5["tau_low"], feather=APP_V5["feather"]).check()
        t0 = time.time()
        for n, it in enumerate(todo):
            if a.budget and (time.time() - t0) / 60 > a.budget:
                print(f"budget reached after {n} frames: run again to go on", flush=True)
                break
            r = s10.read(it)
            codes_f, true = r
            size = (codes_f.shape[1], codes_f.shape[0])
            clip, k = clip_of(it, size)
            work = (Path(a.work) if a.work else out / "work") / s10.file_id(it)
            if work.exists():
                shutil.rmtree(work)                  # an unfinished frame from a stopped run: start it again
            (work / "source").mkdir(parents=True)
            for t, c in enumerate(clip):
                cv2.imwrite(str(work / "source" / f"clip.{1001 + t:06d}.png"), np.ascontiguousarray(c[..., ::-1]))
            write_master(work / "master", [master_ap1(c) for c in clip])
            rr = Rerender(str(work / "source"), APP_V5["condition"], APP_V5["hue"], APP_V5["colour"], APP_V5["level"],
                          APP_V5["smooth"], 0, APP_V5["dip"], 0.0, APP_V5["independent"], calm=APP_V5["calm"],
                          full_last=APP_V5["full_last"], hold_clipped=APP_V5["hold_clipped"],
                          blend_still=APP_V5["blend_still"], hold_calm=APP_V5["hold_calm"], fast_low=a.fast_low,
                          **(STEP17 if a.step17 else {}))
            tf = time.time()
            rep = fill_master(work / "master", work / "filled", model, view, s, ms, APP_V5["window"], APP_V5["overlap"],
                              APP_V5["max_area"], fallback=APP_V5["fallback"], settle_alpha=APP_V5["settle_alpha"],
                              preroll=a.preroll, rerender=rr)
            fill_s = time.time() - tf
            filled = read_frame(sorted((work / "filled").glob("*.exr"))[k])["ap1"]
            codes = clip[k]
            m = codes.max(-1).astype(np.float32) / 255.0
            region = codes.max(-1) >= REGION_CODE
            W = b9.W2020
            ty = true @ W
            my = nits(master_ap1(codes)) @ W
            kexp = s10.fit(my, ty, m)
            row = {"asset_id": it["asset_id"], "kind": it["kind"], "shot": it["shot"], "region_px": int(region.sum()),
                   "fill_seconds": round(fill_s, 2), "generated_fraction": rep["stats"].get("generated_fraction")}
            if kexp is None:
                row["skipped"] = "too few mid-tone pixels"
            else:
                row["master"] = region_scores(my * kexp, ty, region)
                row["filled"] = region_scores((nits(filled) @ W) * kexp, ty, region)
                row["exposure"] = kexp
            with rows_path.open("a") as f:
                f.write(json.dumps(row) + "\n")
            if not a.keep_work:
                shutil.rmtree(work)
            d = (row["filled"][f"pu_{GATED_EV:+.0f}ev"] - row["master"][f"pu_{GATED_EV:+.0f}ev"]) if "filled" in row else None
            print(f"{len(done) + n + 1}/{len(sel)} {it['asset_id']}: {fill_s:.1f} s, PU21 -3 EV fill - master "
                  f"{'skipped' if d is None else f'{d:+.2f} dB'}", flush=True)
    rows = [json.loads(l) for l in rows_path.read_text().splitlines() if l.strip()] if rows_path.exists() else []
    report = {"run": run_id, "scored": len(rows), "selected": len(sel), "complete": len(rows) >= len(sel), "kinds": {}}
    key = f"pu_{GATED_EV:+.0f}ev"
    for kind in ("meridian", "moves"):
        rk = [r for r in rows if r["kind"] == kind and "filled" in r]
        if not rk:
            continue
        diffs = {}
        for r in rk:
            diffs.setdefault(r["shot"], []).append(r["filled"][key] - r["master"][key])
        mean, lo, hi = s10.cluster_bootstrap(diffs)
        rep_k = {"frames": len(rk), "shots": len(diffs), "gain_db": mean, "ci95": [lo, hi],
                 "better_in": sum(r["filled"][key] > r["master"][key] for r in rk),
                 "other_evs": {f"pu_{ev:+.0f}ev": float(np.mean([r["filled"][f"pu_{ev:+.0f}ev"] - r["master"][f"pu_{ev:+.0f}ev"]
                                                                  for r in rk])) for ev in EVS if ev != GATED_EV},
                 "level_stops_master": float(np.median([r["master"]["level_stops"] for r in rk if r["master"]["level_stops"] is not None])),
                 "level_stops_filled": float(np.median([r["filled"]["level_stops"] for r in rk if r["filled"]["level_stops"] is not None])),
                 "fill_seconds_median": float(np.median([r["fill_seconds"] for r in rk]))}
        if kind == "meridian" and a.step17:
            # Step 17's gate (A): no worse than no fill; (B): better than v5, paired by frame
            rep_k["gate_A"] = "PASS" if lo > -0.10 else "FAIL"
            ref = {}
            if a.against and Path(a.against).exists():
                for l in Path(a.against).read_text().splitlines():
                    if l.strip():
                        x = json.loads(l)
                        if "filled" in x:
                            ref[x["asset_id"]] = x
            db = {}
            for r in rk:
                if r["asset_id"] in ref:
                    db.setdefault(r["shot"], []).append(r["filled"][key] - ref[r["asset_id"]]["filled"][key])
            n_pairs = sum(len(v) for v in db.values())
            if n_pairs == len(rk):
                mb, lb, hb = s10.cluster_bootstrap(db)
                rep_k["against_v5"] = {"frames": n_pairs, "gain_db": mb, "ci95": [lb, hb],
                                       "level_stops_v5": float(np.median([ref[r["asset_id"]]["filled"]["level_stops"]
                                                                          for r in rk if ref[r["asset_id"]]["filled"]["level_stops"] is not None]))}
                rep_k["gate_B"] = "PASS" if lb > 0 else "FAIL"
            else:
                rep_k["gate_B"] = f"incomplete: v5 has {n_pairs} of these {len(rk)} frames (finish the v5 reference first)"
            rep_k["gate"] = ("PASS" if rep_k["gate_A"] == "PASS" and rep_k["gate_B"] == "PASS"
                             else "FAIL" if "FAIL" in (rep_k["gate_A"], rep_k["gate_B"]) else "incomplete")
        elif kind == "meridian":
            rep_k["gate"] = "PASS" if lo > 0 else "FAIL"
        else:
            rep_k["gate"] = "reported, not gated (the v5 LoRA v6 starts from saw these scenes)"
        report["kinds"][kind] = rep_k
    report["verdict"] = (report["kinds"].get("meridian", {}).get("gate") if report["complete"] else "incomplete: run again")
    (out / "report.json").write_text(json.dumps(report, indent=1))
    print(json.dumps({"verdict": report["verdict"], **{k: {kk: v[kk] for kk in ("frames", "gain_db", "ci95", "gate")}
                                                       for k, v in report["kinds"].items()}}, indent=1), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
