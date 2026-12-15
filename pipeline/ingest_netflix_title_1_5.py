#!/usr/bin/env python3
"""1.5 Step 19: Netflix Open Content titles FXTD already holds in full (Sparks, Chimera) into the training mix.

Nocturne and Meridian went in on 30 Nov 2026 by hand (scan, pipeline/detect_shots.py, pipeline/prepare_pairs.py
--sdr-render mix2, a manifest). This does the same for a title whose frames are all on G:, in one resumable tool:

  inventory  every --stride-th frame (0.5 s by default) of the title's P3-D65 PQ sequence -> <dst>/source_inventory.jsonl
  shots      pipeline/detect_shots.py (the 30 Nov threshold, set on frames 0.5 s apart) -> source_inventory_shots.jsonl
  pairs      pipeline/prepare_pairs.py with Nocturne's arguments (log2_extended, 1 crop, tonemap-ev 0, mix:v2)
  manifest   <mix>/netflix_open_<title>_manifest.jsonl: the 30 Nov manifest's fields (scene_id per shot, split,
             licence, shot_frames, fps); pairs whose HDR peaks under 1 nit are dropped, as on 30 Nov

    python pipeline/ingest_netflix_title_1_5.py all --title sparks
    python pipeline/ingest_netflix_title_1_5.py all --title chimera
    python pipeline/ingest_netflix_title_1_5.py manifest --title sparks       (one stage; every stage resumes)

Both titles are whole-title train (as Nocturne; Meridian stays the test title), so no title sits in two splits.
Licence: CC BY 4.0 as Netflix offers it (docs/LEGAL_QUESTIONS.md Q1, 30 Nov 2026); attribution in PROVENANCE.json
beside the frames and in the manifest.
"""
from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
import zlib
from collections import defaultdict
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
SOURCES = Path("G:/datasets/sources")
MIX = Path("G:/datasets/corpora/rudra_1_5_mix2")

TITLES = {
    "sparks": {"src": "netflix_sparks", "pattern": r"^(SPARKS_P3_PQ_4000nit)_(\d{5})\.exr$", "fps": 59.94,
               "stride": 30, "encoding": "P3-D65 PQ EXR, 4000-nit grade"},
    "chimera": {"src": "netflix_chimera", "pattern": r"^(Chimera_DCI4k2398p_HDR_P3PQ)_(\d{5})\.tif$", "fps": 23.976,
                "stride": 12, "encoding": "P3-D65 PQ 16-bit TIFF, DCI 4K"},
    # 1.5 checklist row 11 (5 Dec): the titles tmp/STEP19_FETCH_1_5.ps1 downloaded. Their files are already every
    # 12th frame (0.5 s), so the stride keeps each one. Sol Levante is held out (row 18) and the SDR masters are not
    # HDR: neither is ingested.
    "cosmos": {"src": "netflix_open/cosmos/CosmosLaundromat/exr",
               "pattern": r"^(CosmosLaundromat_2k24p_HDR_P3PQ)_(\d{5})\.exr$", "fps": 24.0, "stride": 12,
               "encoding": "P3-D65 PQ EXR, 2048x858, CG (Blender)"},
    # Chimera 23.98p frames fetched on 5 Dec that netflix_chimera (row 3's ingest) does not hold.
    "chimera_more": {"src": "netflix_open/chimera2398/Chimera/tif_DCI4k2398p",
                     "pattern": r"^(Chimera_DCI4k2398p_HDR_P3PQ)_(\d{5})\.tif$", "fps": 23.976, "stride": 12,
                     "encoding": "P3-D65 PQ 16-bit TIFF, DCI 4K", "skip_held_in": "netflix_chimera"},
    # Chimera 59.94p (row 16, 6 Dec): fetched one frame every 30 (0.5 s); the stride keeps each.
    "chimera5994": {"src": "netflix_open/chimera5994/Chimera/tif_DCI4k5994p",
                    "pattern": r"^(Chimera_DCI4k5994p_HDR_P3PQ)_(\d{6})\.tif$", "fps": 59.94, "stride": 30,
                    "encoding": "P3-D65 PQ 16-bit TIFF, DCI 4K, 59.94p"},
}
SPLIT = "train"
LICENCE = {
    "licence_source": "netflix_open",
    "licence_licence": "CC BY 4.0 (Netflix Open Content)",
    "commercial_ok": True,
    "licence_status": "CC BY 4.0 as offered in 2026 (FXTD position 30 Nov 2026, docs/LEGAL_QUESTIONS.md Q1); "
                      "Netflix asked to confirm",
}
MIN_PEAK_NITS = 1.0


def dst_of(title: str, mix: Path = MIX) -> Path:
    return mix / f"netflix_open_{title}"


def pick_frames(numbers: list[int], stride: int) -> list[int]:
    """One frame per stride window from the first frame: the window's first frame that exists (a missing frame
    moves the pick inside its window, never past it)."""
    have = sorted(set(numbers))
    if not have:
        return []
    out, i = [], 0
    for start in range(have[0], have[-1] + 1, stride):
        while i < len(have) and have[i] < start:
            i += 1
        if i < len(have) and have[i] < start + stride:
            out.append(have[i])
    return out


def inventory(title: str, sources: Path = SOURCES, mix: Path = MIX) -> Path:
    cfg = TITLES[title]
    src = sources / cfg["src"]
    rx = re.compile(cfg["pattern"])
    found: dict[int, Path] = {}
    stem = None
    for p in src.iterdir():
        m = rx.match(p.name)
        if m:
            stem = m.group(1)
            found[int(m.group(2))] = p
    if not found:
        raise SystemExit(f"{title}: no frames matching {cfg['pattern']} in {src}")
    keep = pick_frames(list(found), cfg["stride"])
    if cfg.get("skip_held_in"):   # frames another title's ingest already took (same numbers, same movie)
        held = {int(m.group(2)) for p in (sources / cfg["skip_held_in"]).iterdir() if (m := rx.match(p.name))}
        keep = [n for n in keep if n not in held]
    scene = f"{src.as_posix()}::{stem}"
    dst = dst_of(title, mix)
    dst.mkdir(parents=True, exist_ok=True)
    out = dst / "source_inventory.jsonl"
    with out.open("w", encoding="utf-8") as f:
        for n in keep:
            p = found[n]
            f.write(json.dumps({"path": str(p), "suffix": p.suffix.lower(), "bytes": p.stat().st_size, "kind": "image",
                                "encoding_guess": "pq", "encoding_reason": "declared:cli", "scene_id": scene,
                                "is_sequence_member": True, "primaries": "p3d65", "frame_number": n}) + "\n")
    print(f"{title}: {len(keep)} of {len(found)} frames (every {cfg['stride']}th, {cfg['stride'] / cfg['fps']:.2f} s) -> {out}")
    return out


def run(cmd: list[str]) -> int:
    print("  " + " ".join(cmd), flush=True)
    return subprocess.call(cmd, cwd=REPO)


def shots(title: str, mix: Path = MIX, budget: float = 0.0) -> int:
    dst = dst_of(title, mix)
    return run([sys.executable, "pipeline/detect_shots.py", str(dst / "source_inventory.jsonl"),
                "--out", str(dst / "source_inventory_shots.jsonl"), "--cache", str(dst / "_shot_thumbs"),
                "--budget", str(budget)])


def pairs(title: str, mix: Path = MIX) -> int:
    dst = dst_of(title, mix)
    inv = dst / "source_inventory_shots.jsonl"
    if not inv.is_file():
        raise SystemExit(f"{title}: run the shots stage first ({inv} missing)")
    cmd = [sys.executable, "pipeline/prepare_pairs.py", "--inventory", str(inv), "--dst", str(dst),
           "--mode", "log2_extended", "--crops", "1", "--tonemap-ev", "0", "--sdr-render", "mix2"]
    if (dst / "_ingest_config.json").is_file():
        cmd.append("--append")
    return run(cmd)


def shot_spans(inv_rows: list[dict], stride: int) -> dict[str, int]:
    """Each shot's length in source frames: from its first sampled frame to one stride past its last."""
    nums: dict[str, list[int]] = defaultdict(list)
    for r in inv_rows:
        nums[r["shot"]].append(int(r["frame_number"]))
    return {s: max(v) - min(v) + stride for s, v in nums.items()}


def build_manifest(title: str, index_rows: list[dict], inv_rows: list[dict]) -> tuple[list[dict], int]:
    cfg = TITLES[title]
    spans = shot_spans(inv_rows, cfg["stride"])
    shot_of_path = {Path(r["path"]).stem: r["shot"] for r in inv_rows}
    out, dropped = [], 0
    for r in index_rows:
        if float(r.get("peak_nits") or 0.0) < MIN_PEAK_NITS:
            dropped += 1
            continue
        stem = Path(str(r.get("asset_id", ""))).name.split("_", 1)[-1]
        shot = r.get("source_take") or shot_of_path.get(stem)
        if not shot:
            raise SystemExit(f"{title}: no shot for {r.get('asset_id')}")
        rec = dict(r)
        rec.update({"scene_id": f"netflix_open/{shot}", "split": SPLIT, "shot": shot, "title": title, **LICENCE,
                    "scene_id_title": r["scene_id"], "shot_frames": spans[shot], "fps": cfg["fps"]})
        out.append(rec)
    return out, dropped


def manifest(title: str, mix: Path = MIX) -> Path:
    dst = dst_of(title, mix)
    idx = [json.loads(l) for l in (dst / "pairs_index.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
    inv = [json.loads(l) for l in (dst / "source_inventory_shots.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
    rows, dropped = build_manifest(title, idx, inv)
    out = mix / f"netflix_open_{title}_manifest.jsonl"
    out.write_text("".join(json.dumps(r) + "\n" for r in rows), encoding="utf-8")
    shots_n = len({r["shot"] for r in rows})
    hours = sum(spans / TITLES[title]["fps"] for spans in shot_spans(inv, TITLES[title]["stride"]).values()) / 3600
    print(f"{title}: {len(rows)} pairs in {shots_n} shots ({dropped} dropped: HDR peak under {MIN_PEAK_NITS} nit), "
          f"{hours:.3f} h of source -> {out}")
    if len(rows) < 0.9 * len(inv):
        print(f"  note: {len(inv) - len(idx)} inventory frames have no pair yet: run the pairs stage again")
    return out


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("stage", choices=("inventory", "shots", "pairs", "manifest", "all"))
    ap.add_argument("--title", required=True, choices=list(TITLES))
    ap.add_argument("--sources", type=Path, default=SOURCES)
    ap.add_argument("--mix", type=Path, default=MIX)
    ap.add_argument("--budget", type=float, default=0.0, help="shots stage: seconds per run (0 = no limit)")
    a = ap.parse_args(argv)
    if a.stage in ("inventory", "all"):
        inv = dst_of(a.title, a.mix) / "source_inventory.jsonl"
        if a.stage == "inventory" or not inv.is_file():
            inventory(a.title, a.sources, a.mix)
    if a.stage in ("shots", "all"):
        if (rc := shots(a.title, a.mix, a.budget)) != 0:
            return rc
    if a.stage in ("pairs", "all"):
        if (rc := pairs(a.title, a.mix)) != 0:
            return rc
    if a.stage in ("manifest", "all"):
        manifest(a.title, a.mix)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
