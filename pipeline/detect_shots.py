#!/usr/bin/env python3
"""1.5 Step 8: find the cuts in a sampled image sequence, so a film is graded (and counted) shot by shot.

A downloaded title (Netflix's Meridian, Nocturne) is one image sequence: scan_sources gives it one scene_id, so
pipeline/sdr_paths.py would draw one SDR recipe for the whole film and the data report would count one shot. This
reads a small thumbnail of each frame (cached, resumable), marks a cut where consecutive thumbnails differ by more
than --threshold (default 2.0, set on Meridian and Nocturne sampled every 0.5 s: their 90th-95th percentile; mean absolute difference of their log-luminance, after matching their means, plus a
luminance-histogram distance), and writes `shot` (title:shot number) into each inventory record. The scene_id is
kept, so train / held-out splits still keep a whole title on one side.

    python pipeline/detect_shots.py INVENTORY.jsonl --out INVENTORY_shots.jsonl --cache DIR --budget 160
"""
from __future__ import annotations

import argparse
import json
import zlib
import sys
import time
from collections import defaultdict
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

THUMB = (64, 36)


def thumb(path: str, encoding: str) -> np.ndarray:
    import cv2
    from training.prepare_training_data import read_exr, to_scene_linear
    p = Path(path)
    if p.suffix.lower() == ".exr":
        data = read_exr(p)
    else:
        img = cv2.imread(str(p), cv2.IMREAD_UNCHANGED)
        if img is None:
            raise OSError(f"cannot read {p}")
        data = img[..., :3][..., ::-1].astype(np.float32) / (65535.0 if img.dtype == np.uint16 else 255.0)
    lin = to_scene_linear(data, encoding)
    small = cv2.resize(lin, THUMB, interpolation=cv2.INTER_AREA)
    return np.log2(np.maximum(small @ np.array([0.2627, 0.678, 0.0593], np.float32), 1e-4)).astype(np.float32)


def distance(a: np.ndarray, b: np.ndarray) -> float:
    d = (a - a.mean()) - (b - b.mean())
    ha, _ = np.histogram(a, bins=24, range=(-14, 6))
    hb, _ = np.histogram(b, bins=24, range=(-14, 6))
    return float(np.abs(d).mean() + 0.5 * np.abs(ha / ha.sum() - hb / hb.sum()).sum())


def cuts(thumbs: list[np.ndarray], threshold: float) -> list[int]:
    """Shot number of each frame (0, 0, 1, 1, 1, 2, ...)."""
    shot, out = 0, []
    for i, t in enumerate(thumbs):
        if i and distance(thumbs[i - 1], t) > threshold:
            shot += 1
        out.append(shot)
    return out


def cache_file(cache: Path, r: dict) -> Path:
    """A thumbnail's cache file: the frame's name plus a hash of its full path and encoding (PR #109 review: two
    sequences with frame_000001.exr shared one file, and the second read the first's thumbnail)."""
    key = zlib.crc32(f"{r['path']}|{r.get('encoding_guess', '')}".encode("utf-8")) & 0xFFFFFFFF
    return cache / f"{Path(r['path']).stem}_{key:08x}.npy"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("inventory")
    ap.add_argument("--out", required=True)
    ap.add_argument("--cache", required=True, type=Path)
    ap.add_argument("--threshold", type=float, default=2.0)
    ap.add_argument("--budget", type=float, default=0.0, help="seconds; 0 = no limit. Re-run to resume")
    ap.add_argument("--part", default="0/1", help="k/n: thumbnail only every n-th frame from k (parallel workers)")
    a = ap.parse_args(argv)
    a.cache.mkdir(parents=True, exist_ok=True)
    recs = [json.loads(l) for l in Path(a.inventory).read_text(encoding="utf-8").splitlines() if l.strip()]
    t0, missing = time.monotonic(), 0
    k, n = (int(v) for v in a.part.split("/"))
    for i, r in enumerate(recs):
        if i % n != k:
            if not cache_file(a.cache, r).is_file():
                missing += 1
            continue
        c = cache_file(a.cache, r)
        if c.is_file():
            continue
        if a.budget and time.monotonic() - t0 > a.budget:
            missing += 1
            continue
        np.save(c, thumb(r["path"], r["encoding_guess"]))
    if missing:
        print(f"thumbnails: {missing} left; re-run to resume")
        return 3
    by_scene = defaultdict(list)
    for r in recs:
        by_scene[r["scene_id"]].append(r)
    for scene, rs in by_scene.items():
        rs.sort(key=lambda r: r["path"])
        shots = cuts([np.load(cache_file(a.cache, r)) for r in rs], a.threshold)
        title = scene.rsplit("::", 1)[-1]
        for r, s in zip(rs, shots):
            r["shot"] = f"{title}:{s:04d}"
        print(f"{title}: {len(rs)} frames, {shots[-1] + 1} shots")
    Path(a.out).write_text("".join(json.dumps(r) + "\n" for r in recs), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
