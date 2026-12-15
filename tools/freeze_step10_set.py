#!/usr/bin/env python3
"""1.5 Step 10: freeze the test frames the gate is scored on, before any training (configs/experiments/
step10_time_aware_residual_1_5.json).

From the registered test sets only: Meridian (netflix_open_manifest.jsonl split test) and the Poly Haven camera
moves (moves/video_manifest_split.jsonl split test). Frames are picked by a salted SHA-256 ranking of their ids, so
the choice is fixed by the rule, not by anyone looking at pictures: up to --per-shot frames of each Meridian shot and
one frame (the middle one) of each test clip. Every picked file is hashed, so a later run can show it scored the
same frames.

    python tools/freeze_step10_set.py --root G:/datasets/corpora/rudra_1_5_mix2 --out configs/compare_set_step10.json
    python tools/freeze_step10_set.py --check configs/compare_set_step10.json [--path-map G:/datasets=/mnt/g/datasets]

Hashing is resumable: --budget seconds per call; re-run until it says "frozen".
"""
from __future__ import annotations

import argparse
import hashlib
import json
import time
from collections import defaultdict
from pathlib import Path

SALT = "rudra-step10-v1|"


def rank(key: str) -> str:
    return hashlib.sha256((SALT + key).encode("utf-8")).hexdigest()


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def remap(p: str, maps: list[tuple[str, str]]) -> Path:
    s = str(p).replace("\\", "/")
    for a, b in maps:
        a = a.replace("\\", "/")
        if s.lower().startswith(a.lower()):
            s = b + s[len(a):]
            break
    return Path(s)


def pick(root: Path, per_shot: int) -> list[dict]:
    items = []
    shots: dict[str, list[dict]] = defaultdict(list)
    for line in (root / "netflix_open_manifest.jsonl").read_text(encoding="utf-8").splitlines():
        if line.strip():
            r = json.loads(line)
            if r.get("split") == "test":
                shots[r.get("shot") or r["scene_id"]].append(r)
    for shot, rs in sorted(shots.items()):
        for r in sorted(rs, key=lambda r: rank(r["asset_id"]))[:per_shot]:
            items.append({"kind": "meridian", "shot": shot, "asset_id": r["asset_id"], "sdr_path": r["sdr_path"],
                          "hdr_path": r["hdr_path"], "metadata_path": r.get("metadata_path"),
                          "hdr_encoding": r.get("hdr_encoding"), "sdr_curve": r.get("sdr_curve")})
    for line in (root / "moves" / "video_manifest_split.jsonl").read_text(encoding="utf-8").splitlines():
        if line.strip():
            c = json.loads(line)
            if c.get("split") == "test":
                i = len(c["sdr_frames"]) // 2
                items.append({"kind": "moves", "shot": c["clip_id"], "asset_id": Path(c["sdr_frames"][i]).stem,
                              "sdr_path": c["sdr_frames"][i], "hdr_path": c["hdr_frames"][i], "frame": i})
    return items


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", type=Path)
    ap.add_argument("--out", type=Path, default=Path("configs/compare_set_step10.json"))
    ap.add_argument("--per-shot", type=int, default=2)
    ap.add_argument("--budget", type=float, default=0.0, help="seconds of hashing this call; 0 = all")
    ap.add_argument("--path-map", action="append", default=[], help="FROM=TO for reading the files here")
    ap.add_argument("--check", type=Path)
    a = ap.parse_args(argv)
    maps = [tuple(m.split("=", 1)) for m in a.path_map]
    if a.check:
        s = json.loads(a.check.read_text(encoding="utf-8"))
        bad = [it["asset_id"] for it in s["items"]
               if sha256(remap(it["sdr_path"], maps)) != it["sdr_sha256"] or sha256(remap(it["hdr_path"], maps)) != it["hdr_sha256"]]
        print("same files" if not bad else f"{len(bad)} changed, e.g. {bad[:3]}")
        return 0 if not bad else 1
    prev = {}
    if a.out.exists():
        old = json.loads(a.out.read_text(encoding="utf-8"))
        prev = {it["asset_id"]: it for it in old["items"]}
    items = pick(a.root, a.per_shot)
    t0, left = time.monotonic(), 0
    for it in items:
        p = prev.get(it["asset_id"], {})
        if p.get("sdr_sha256") and p.get("hdr_sha256"):
            it["sdr_sha256"], it["hdr_sha256"] = p["sdr_sha256"], p["hdr_sha256"]
            continue
        if a.budget and time.monotonic() - t0 > a.budget:
            left += 1
            continue
        it["sdr_sha256"] = sha256(remap(it["sdr_path"], maps))
        it["hdr_sha256"] = sha256(remap(it["hdr_path"], maps))
    inputs = {"netflix_open_manifest": str(a.root / "netflix_open_manifest.jsonl"),
              "moves_video_manifest": str(a.root / "moves" / "video_manifest_split.jsonl")}
    out = {"name": "compare_set_step10", "created": time.strftime("%Y-%m-%d"), "salt": SALT,
           "rule": f"registered test sets only; up to {a.per_shot} frames per Meridian shot and the middle frame of each "
                   "moves test clip, by salted SHA-256 rank of the id (tools/freeze_step10_set.py)",
           "inputs": inputs, "inputs_sha256": {k: sha256(Path(v)) for k, v in inputs.items()},
           "counts": {k: sum(1 for it in items if it["kind"] == k) for k in ("meridian", "moves")},
           "frozen": left == 0, "items": items}
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text(json.dumps(out, indent=1), encoding="utf-8")
    print(f"{len(items)} frames ({out['counts']}); " + ("frozen" if left == 0 else f"{left} left to hash: run again"))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
