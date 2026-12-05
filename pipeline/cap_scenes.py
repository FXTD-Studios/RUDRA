#!/usr/bin/env python3
"""1.5 Step 8: no scene may be most of what a model learns.

The data report's gate (configs/data_gate_1_5.json) holds the largest scene under 5 % of the records; today the
HdM Bar-Scene is 27 % of corpus_v4c. This writes a NEW manifest with each scene's training records capped,
keeping frames evenly spread through the scene (by frame number, then asset id), so no information is lost
beyond repeats of the same scene. Validation and test records are kept as they are (the benches read them).

    python pipeline/cap_scenes.py G:\\datasets\\corpora\\corpus_v4c\\sdr_hdr_manifest.jsonl \\
        --out G:\\datasets\\corpora\\corpus_v4c\\sdr_hdr_manifest_capped.jsonl --max-share 0.05

--max-share finds the largest per-scene cap N under which the largest scene is at most that share of the
training records; --max-records sets N directly. Nothing is deleted; the input is never written.
"""
from __future__ import annotations

import argparse
import json
from collections import defaultdict
from pathlib import Path


def cap_for_share(counts: list[int], share: float) -> int:
    """The largest N with max(min(c, N)) / sum(min(c, N)) <= share (0 when no N gets there)."""
    if not counts:
        return 0
    lo, hi, best = 1, max(counts), 0
    while lo <= hi:
        n = (lo + hi) // 2
        capped = [min(c, n) for c in counts]
        if max(capped) / sum(capped) <= share:
            best, lo = n, n + 1
        else:
            hi = n - 1
    return best


def spread(rows: list[dict], n: int) -> list[dict]:
    rows = sorted(rows, key=lambda r: (int(r.get("frame_index") or 0), str(r.get("asset_id", ""))))
    if len(rows) <= n:
        return rows
    if n == 1:
        return [rows[len(rows) // 2]]
    return [rows[round(i * (len(rows) - 1) / (n - 1))] for i in range(n)]


def cap(rows: list[dict], max_share: float | None = None, max_records: int | None = None,
        splits: tuple[str, ...] = ("train",)) -> tuple[list[dict], dict]:
    by_scene: dict[str, list[dict]] = defaultdict(list)
    kept_aside = []
    for r in rows:
        (by_scene[r["scene_id"]] if r.get("split", "train") in splits else kept_aside).append(r)
    counts = [len(v) for v in by_scene.values()]
    # PR #109 review: 0 is a value, not "no cap" (it used to keep every record).
    if max_records is not None and max_records <= 0:
        raise SystemExit("--max-records must be a positive number of records")
    if max_share is not None and not 0.0 < max_share <= 1.0:
        raise SystemExit("--max-share must be in (0, 1]")
    n = max_records if max_records is not None else cap_for_share(counts, 1.0 if max_share is None else max_share)
    if n <= 0:
        raise SystemExit(f"no per-scene cap reaches a {max_share} share with {len(counts)} scenes "
                         f"(it needs at least {int(1 / max_share) + 1} scenes)")
    out = []
    capped_scenes = 0
    for scene, rs in by_scene.items():
        keep = spread(rs, n)
        capped_scenes += len(keep) < len(rs)
        out += keep
    total = len(out)
    largest = max((min(c, n) for c in counts), default=0)
    stats = {"cap_per_scene": n, "scenes": len(counts), "scenes_capped": capped_scenes,
             "records_in": len(rows), "train_in": sum(counts), "train_out": total,
             "kept_other_splits": len(kept_aside), "largest_scene_share": largest / total if total else 0.0}
    order = {id(r): i for i, r in enumerate(rows)}
    return sorted(out + kept_aside, key=lambda r: order[id(r)]), stats


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("manifest")
    ap.add_argument("--out", required=True)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--max-share", type=float)
    g.add_argument("--max-records", type=int)
    ap.add_argument("--splits", default="train", help="the splits capped (comma list); the rest are kept as they are")
    a = ap.parse_args(argv)
    if Path(a.out).resolve() == Path(a.manifest).resolve():
        raise SystemExit("--out must be a new file: the input manifest is never written")
    rows = [json.loads(l) for l in Path(a.manifest).read_text(encoding="utf-8").splitlines() if l.strip()]
    out, stats = cap(rows, a.max_share, a.max_records, tuple(s.strip() for s in a.splits.split(",")))
    Path(a.out).write_text("".join(json.dumps(r) + "\n" for r in out), encoding="utf-8")
    Path(a.out).with_suffix(".cap.json").write_text(json.dumps({**stats, "source": a.manifest}, indent=1), encoding="utf-8")
    print(json.dumps(stats, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
