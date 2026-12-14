"""BM1, step 5: the fresh scenes split into the frozen test set and the head-to-head (competitor) set, by scene,
before any tool is run on them, from the screen's scene list alone (no frame is read).

    python tools/bm1/split.py reports/bm1/fresh_screen/scene_list.txt

Each scene goes to one split with all its clips. The competitor set takes 10 scenes (20 clips) stratified by kind
(day environment 4, night sky 1, night environment 1, indoor 1, evening 2, day sky 1), each kind's scenes ranked by
sha256(seed + name), lowest first; everything else is test. Writes configs/benchmark_hdr_v1/fresh_split.json and
refuses to overwrite it.
"""
from __future__ import annotations

import hashlib
import json
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
OUT = REPO / "configs" / "benchmark_hdr_v1" / "fresh_split.json"
SEED = "20261212"
QUOTA = {"DayEnvironment": 4, "NightSky": 1, "NightEnvironment": 1, "IndoorEnvironment": 1, "Evening": 2, "DaySky": 1}


def kind(scene: str) -> str:
    k = re.sub(r"HDRI.*$", "", scene)
    return "Evening" if k.startswith("Evening") else k


def rank(scene: str) -> str:
    return hashlib.sha256((SEED + scene).encode()).hexdigest()


def split(scenes: list[str]) -> dict:
    comp = []
    for k, n in QUOTA.items():
        comp += sorted((s for s in scenes if kind(s) == k), key=rank)[:n]
    test = sorted(s for s in scenes if s not in comp)
    return {"competitor": sorted(comp), "test": test}


def main(argv=None) -> int:
    argv = sys.argv[1:] if argv is None else argv
    lst = Path(argv[0])
    scenes = sorted({Path(l.strip()).stem for l in lst.read_text(encoding="utf-8").splitlines() if l.strip()})
    s = split(scenes)
    if OUT.exists():
        print(f"{OUT} exists: not overwritten", file=sys.stderr)
        return 1
    OUT.write_text(json.dumps({
        "what": "BM1 fresh scenes by split, drawn before any tool ran on them (12 Dec 2026)",
        "from": str(lst).replace("\\", "/"), "scene_list_sha256": hashlib.sha256(lst.read_bytes()).hexdigest(),
        "rule": __doc__.split("\n\n")[1].replace("\n", " "), "seed": SEED, "quota": QUOTA,
        "counts": {k: len(v) for k, v in s.items()}, **s}, indent=1) + "\n", encoding="utf-8")
    print({k: len(v) for k, v in s.items()}, "->", OUT)
    return 0


if __name__ == "__main__":
    sys.exit(main())
