#!/usr/bin/env python3
"""1.5 Step 8: keep the benchmark's scenes out of training when a new set renders them again.

The mix:v2 camera moves render the same Poly Haven panoramas corpus_v4c's val / test scenes came from (at 4K,
where v4c used 2K): 44 of its 97 val and 50 of its 98 test panoramas. build_video_manifest.py writes no split,
so the loader would cut its own and put those scenes in training. This writes a NEW manifest where every scene
the reference manifest holds out keeps the reference's split, and the rest is train (no new benchmark scenes:
the benches stay the ones already published).

    python pipeline/assign_splits.py G:\\datasets\\corpora\\rudra_1_5_mix2\\moves\\video_manifest.jsonl \\
        --reference G:\\datasets\\corpora\\corpus_v4c\\sdr_hdr_manifest.jsonl \\
        --out G:\\datasets\\corpora\\rudra_1_5_mix2\\moves\\video_manifest_split.jsonl

Scenes match by their panorama or shot name: the last path part and the "::" stem, lower case, without the
extension, a "tif:" prefix or a resolution suffix (_1k, _2k, _4k, _8k, _16k). Pair and video manifests both
work (each row has a scene_id). A scene the reference holds out in two splits is an error (a broken reference).
"""
from __future__ import annotations

import argparse
import json
import re
from collections import Counter
from pathlib import Path

_RES = re.compile(r"_(1|2|4|8|16)k$")


def scene_name(scene_id: str) -> str:
    s = str(scene_id).replace("\\", "/")
    if s.startswith("tif:"):
        s = s[4:]
    tail = s.rsplit("::", 1)[-1] if "::" in s else s
    tail = tail.rstrip("/").rsplit("/", 1)[-1]
    for ext in (".exr", ".hdr", ".png", ".tif", ".tiff"):
        if tail.lower().endswith(ext):
            tail = tail[: -len(ext)]
    return _RES.sub("", tail.lower())


def held_out(reference_rows) -> dict[str, str]:
    out: dict[str, str] = {}
    for r in reference_rows:
        split = r.get("split", "train")
        if split == "train":
            continue
        name = scene_name(r["scene_id"])
        if out.get(name, split) != split:
            raise SystemExit(f"reference holds {name!r} out in both {out[name]} and {split}")
        out[name] = split
    return out


def assign(rows, held: dict[str, str]) -> tuple[list[dict], dict]:
    out, counts = [], Counter()
    for r in rows:
        r = dict(r)
        r["split"] = held.get(scene_name(r["scene_id"]), "train")
        counts[r["split"]] += 1
        out.append(r)
    scenes = Counter((scene_name(r["scene_id"]), r["split"]) for r in out)
    per_split = Counter(s for _, s in scenes)
    return out, {"rows": dict(counts), "scenes": dict(per_split)}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("manifest")
    ap.add_argument("--reference", action="append", required=True, help="a manifest whose val / test scenes stay held out")
    ap.add_argument("--out", required=True)
    a = ap.parse_args(argv)
    if Path(a.out).resolve() == Path(a.manifest).resolve():
        raise SystemExit("--out must be a new file: the input manifest is never written")
    held: dict[str, str] = {}
    for ref in a.reference:
        rows = [json.loads(l) for l in Path(ref).read_text(encoding="utf-8").splitlines() if l.strip()]
        for k, v in held_out(rows).items():
            if held.get(k, v) != v:
                raise SystemExit(f"references disagree on {k!r}: {held[k]} and {v}")
            held[k] = v
    rows = [json.loads(l) for l in Path(a.manifest).read_text(encoding="utf-8").splitlines() if l.strip()]
    out, stats = assign(rows, held)
    Path(a.out).write_text("".join(json.dumps(r) + "\n" for r in out), encoding="utf-8", newline="\n")
    print(json.dumps({**stats, "held_out_names": len(held)}, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
