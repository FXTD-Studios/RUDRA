#!/usr/bin/env python3
"""1.5 Step 10: real-camera clips of consecutive frames from the Netflix Open Content titles FXTD holds whole:
Chimera (P3-D65 PQ TIFFs, 23.976 fps) and Sparks (the 4,000-nit P3-D65 PQ master, EXR). Both CC BY 4.0
(PROVENANCE.json beside Chimera, _manifest.json + licence.txt beside Sparks; docs/LEGAL_QUESTIONS.md Q1).

    # 1. an inventory of 9-frame clips, one start every --chimera-every / --sparks-every frames, inside unbroken runs
    python tools/build_netflix_clips_1_5.py inventory --out G:/datasets/corpora/rudra_1_5_mix2/netflix_clips
    # 2. the pairs, one mix:v2 grade per clip (the clip is the inventory's shot)
    python pipeline/prepare_pairs.py --inventory <out>/source_inventory.jsonl --dst <out> --mode log2_extended \\
        --crops 1 --tonemap-ev 0 --sdr-render mix2 [--append]
    # 3. the clip manifest: whole clips only, no clip across a cut, no near-black clip; val by 600-frame block
    python tools/build_netflix_clips_1_5.py manifest --out <out>

The manifest (video_manifest.jsonl) has the camera moves' layout (clip_id, scene_id, frame_numbers, sdr_frames,
hdr_frames, split) plus title and licence; training/step10_data.py reads it as source "netflix_clips". No test split:
the gate's test sets stay Meridian and the moves (registered).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
from collections import defaultdict
from pathlib import Path

import numpy as np

CLIP = 9
BLOCK = 600            # frames per split block: whole blocks go to val, so a val clip's neighbours are val too
VAL_EVERY = 10         # one block in ten
TITLES = {
    "chimera": {"glob": "Chimera_DCI4k2398p_HDR_P3PQ_*.tif", "fps": 23.976},
    "sparks": {"glob": "SPARKS_P3_PQ_4000nit_*.exr", "fps": 24.0},
}
LICENCE = "CC BY 4.0, (c) Netflix, Inc., Netflix Open Content (https://opencontent.netflix.com/)"


def runs(nums: list[int]) -> list[tuple[int, int]]:
    out, s, p = [], nums[0], nums[0]
    for n in nums[1:]:
        if n != p + 1:
            out.append((s, p)); s = n
        p = n
    out.append((s, p))
    return out


def cmd_inventory(a) -> int:
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    rows = []
    for title, src, every in (("chimera", a.chimera_dir, a.chimera_every), ("sparks", a.sparks_dir, a.sparks_every)):
        files = {int(re.findall(r"(\d+)\.\w+$", p.name)[0]): p for p in Path(src).glob(TITLES[title]["glob"])}
        if not files:
            raise SystemExit(f"{title}: no frames in {src}")
        clips = 0
        for s, e in runs(sorted(files)):
            for start in range(s, e - CLIP + 2, every):
                for n in range(start, start + CLIP):
                    p = files[n]
                    rows.append({"path": str(p), "suffix": p.suffix.lower(), "bytes": p.stat().st_size, "kind": "image",
                                 "encoding_guess": "pq", "encoding_reason": "declared:build_netflix_clips_1_5",
                                 "primaries": "p3d65", "scene_id": f"netflix_clips/{title}:{start // BLOCK:03d}",
                                 "is_sequence_member": True, "shot": f"{title}:{start:05d}", "title": title,
                                 "clip_start": start, "frame": n})
                clips += 1
        print(f"{title}: {clips} clips of {CLIP} frames from {len(files)} frames")
    (out / "source_inventory.jsonl").write_text("".join(json.dumps(r) + "\n" for r in rows), encoding="utf-8")
    print(f"{len(rows)} frames -> {out / 'source_inventory.jsonl'}")
    return 0


def cmd_manifest(a) -> int:
    import cv2
    out = Path(a.out)
    inv = {r["path"]: r for r in (json.loads(l) for l in (out / "source_inventory.jsonl").read_text(encoding="utf-8").splitlines() if l.strip())}
    idx = [json.loads(l) for l in (out / "pairs_index.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
    meta = {}
    for r in idx:
        m = json.loads(Path(r["metadata_path"]).read_text(encoding="utf-8"))
        meta[r["asset_id"]] = (inv.get(m["source_path"]) or {}, r)
    clips = defaultdict(list)
    for inv_r, r in meta.values():
        if inv_r:
            clips[inv_r["shot"]].append((inv_r["frame"], inv_r, r))
    kept, why = [], defaultdict(int)
    for shot, fs in sorted(clips.items()):
        fs.sort(key=lambda x: x[0])
        if len(fs) != CLIP or [f[0] for f in fs] != list(range(fs[0][0], fs[0][0] + CLIP)):
            why["incomplete"] += 1; continue
        if float(fs[CLIP // 2][2].get("peak_nits") or 0) < a.min_peak_nits:
            why["dark"] += 1; continue
        sdr = [cv2.imread(f[2]["sdr_path"], cv2.IMREAD_COLOR) for f in fs]
        if any(s is None for s in sdr):
            why["unreadable"] += 1; continue
        small = [cv2.resize(s, (160, 90), interpolation=cv2.INTER_AREA).astype(np.float32) / 255.0 for s in sdr]
        steps = [float(np.abs(x - y).mean()) for x, y in zip(small, small[1:])]
        if max(steps) > a.cut and max(steps) > 4 * (np.median(steps) + 1e-3):
            why["cut"] += 1; continue
        title, start = fs[0][1]["title"], fs[0][1]["clip_start"]
        block = start // BLOCK
        val = int(hashlib.sha256(f"{title}:{block}".encode()).hexdigest()[:8], 16) % VAL_EVERY == 0
        kept.append({"clip_id": f"netflix_clips/{shot}:{start}-{start + CLIP - 1}:1", "scene_id": f"netflix_clips/{title}:{block:03d}",
                     "frame_numbers": [f[0] for f in fs], "frame_step": 1, "fps": TITLES[title]["fps"],
                     "sdr_frames": [f[2]["sdr_path"] for f in fs], "hdr_frames": [f[2]["hdr_path"] for f in fs],
                     "split": "val" if val else "train", "title": title, "licence": LICENCE,
                     "peak_nits": float(fs[CLIP // 2][2].get("peak_nits") or 0), "max_step": round(max(steps), 4)})
    (out / "video_manifest.jsonl").write_text("".join(json.dumps(c) + "\n" for c in kept), encoding="utf-8")
    by = defaultdict(int)
    for c in kept:
        by[(c["title"], c["split"])] += 1
    summary = {"clips_kept": len(kept), "by_title_split": {f"{t}/{s}": n for (t, s), n in sorted(by.items())},
               "dropped": dict(why), "min_peak_nits": a.min_peak_nits, "cut_threshold": a.cut}
    (out / "video_manifest.summary.json").write_text(json.dumps(summary, indent=1), encoding="utf-8")
    print(json.dumps(summary, indent=1))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    i = sub.add_parser("inventory")
    i.add_argument("--out", required=True)
    i.add_argument("--chimera-dir", default="G:/datasets/sources/netflix_chimera")
    i.add_argument("--sparks-dir", default="G:/datasets/sources/netflix_sparks")
    i.add_argument("--chimera-every", type=int, default=40)
    i.add_argument("--sparks-every", type=int, default=48)
    m = sub.add_parser("manifest")
    m.add_argument("--out", required=True)
    m.add_argument("--min-peak-nits", type=float, default=50.0)
    m.add_argument("--cut", type=float, default=0.12, help="mean |SDR step| (0..1) above which a clip holds a cut")
    a = ap.parse_args(argv)
    return {"inventory": cmd_inventory, "manifest": cmd_manifest}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
