#!/usr/bin/env python3
"""1.5 Step 11 (AI fill v6): the v6 sampling file over the v5 clip store.

v5's sampling (tools/genfill_v5_weights.py, sampling_v5.json) with one change: every clip rendered from a Poly Haven
panorama that the mix:v2 camera moves hold out (their test and val splits: the scenes v6's gate part (4) and Step 10
were measured on) gets weight 0 and leaves the dev monitor. The v5 store's clips from those panoramas are new renders
of the same scenes, so training on them would let v6 see the held-out scenes.

    python tools/genfill_v6_weights.py [--store G:/datasets/corpora/research_genfill_clips_v5_20261122]
        [--moves G:/datasets/corpora/rudra_1_5_mix2/moves/video_manifest_split.jsonl] [--out <store>/sampling_v6.json]
"""
from __future__ import annotations

import argparse
import hashlib
import json
from collections import Counter
from pathlib import Path


def sha(p: Path) -> str:
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def scene_key(s: str) -> str:
    """'ph:air_museum_playground', 'tif:air_museum_playground_4k', 'phhdri:air_museum_playground_2k.exr' -> the name."""
    s = s.split(":", 1)[-1].lower()
    for suf in (".exr", ".hdr", ".tif"):
        s = s.removesuffix(suf)
    for suf in ("_1k", "_2k", "_4k", "_8k"):
        s = s.removesuffix(suf)
    return s


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--store", default="G:/datasets/corpora/research_genfill_clips_v5_20261122")
    ap.add_argument("--moves", default="G:/datasets/corpora/rudra_1_5_mix2/moves/video_manifest_split.jsonl")
    ap.add_argument("--out", default="")
    a = ap.parse_args(argv)
    store = Path(a.store)
    v5 = json.loads((store / "sampling_v5.json").read_text(encoding="utf-8"))
    if v5["clips_jsonl_sha256"] != sha(store / "clips.jsonl"):
        raise SystemExit("sampling_v5.json does not match this store's clips.jsonl")
    held = {scene_key(json.loads(l)["scene_id"]) for l in Path(a.moves).read_text(encoding="utf-8").splitlines()
            if l.strip() and json.loads(l)["split"] in ("test", "val")}
    meta = {(m["shard"], int(m["index"])): m for m in
            (json.loads(l) for l in (store / "clips.jsonl").read_text(encoding="utf-8").splitlines() if l.strip())}
    rows, dropped = [], Counter()
    for r in v5["rows"]:
        m = meta[(r["shard"], int(r["index"]))]
        r = dict(r)
        polyhaven = str(m.get("source", "")).startswith("polyhaven") or m["scene_id"].startswith("ph:")
        if polyhaven and scene_key(m["scene_id"]) in held:
            dropped[m["scene_id"]] += 1
            r["weight"], r["dev_monitor"], r["v6_held_out"] = 0.0, False, True
        rows.append(r)
    out = {**{k: v for k, v in v5.items() if k != "rows"},
           "id": "genfill_v6_sampling", "written_by": "tools/genfill_v6_weights.py",
           "tool_sha256": sha(Path(__file__)), "parent": "sampling_v5.json",
           "v6_held_out": {"why": "panoramas the mix:v2 camera moves hold out (test and val): Step 10's and v6's held-out scenes",
                           "moves_manifest": str(a.moves), "moves_manifest_sha256": sha(Path(a.moves)),
                           "scenes": len(dropped), "clips": sum(dropped.values()), "list": sorted(dropped)},
           "rows": rows}
    dst = Path(a.out) if a.out else store / "sampling_v6.json"
    dst.write_text(json.dumps(out, indent=1), encoding="utf-8")
    train_left = sum(1 for r in rows if r["split"] == "train" and r["weight"] > 0)
    print(f"{len(dropped)} held-out scenes, {sum(dropped.values())} clips at weight 0; {train_left} train clips drawn -> {dst}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
