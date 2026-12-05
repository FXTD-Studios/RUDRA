#!/usr/bin/env python3
"""1.5 checklist row 14: Tears of Steel original footage (Blender Foundation, mango.blender.org, CC BY 3.0) from the
Xiph.org media mirror: live action shot on a Sony F65, decoded from the camera raw to linear OpenEXR (half float).
A real cinema camera not yet in the mix, scene-linear: HDR truth for training.

Layout on the mirror (README.txt beside the folders): tearsofsteel-footage-exr/<take>/linear/<take>_NNNNN.exr at
4096x2160, and where present linear_hd/ at 1920x1012. The HD copies are used by default (the mix is 1280x720) and
are about a fifth of the size. One frame in every --stride (12: 0.5 s at 24 fps), a --budget-gb cap, resumable
(a finished file is skipped, a .part is fetched again), every take's frames listed in PROVENANCE.json.

    python pipeline/fetch_tears_of_steel_1_5.py --plan                       # takes and frames, no download
    python pipeline/fetch_tears_of_steel_1_5.py --dest G:/datasets/sources/tears_of_steel --budget-gb 60

Licence: Creative Commons Attribution 3.0, (CC) Blender Foundation | mango.blender.org. Actors keep their personality
and privacy rights (mango.blender.org, 15 Mar 2013): frames are used to train, never shown or published.
Stdlib only.
"""
from __future__ import annotations

import argparse
import html.parser
import json
import re
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

MIRRORS = ("https://media.xiph.org/tearsofsteel/tearsofsteel-footage-exr/",
           "https://ftp.lysator.liu.se/pub/xiph/media/tearsofsteel/tearsofsteel-footage-exr/")
UA = {"User-Agent": "RUDRA-HDR/1.5 (+https://github.com/fxtdstudios/RUDRA)"}
FRAME = re.compile(r"^(.+)_(\d{4,6})\.exr$")


class Links(html.parser.HTMLParser):
    def __init__(self):
        super().__init__()
        self.hrefs: list[str] = []

    def handle_starttag(self, tag, attrs):
        if tag == "a":
            h = dict(attrs).get("href")
            if h and not h.startswith(("?", "/", "http", "..")):
                self.hrefs.append(h)


def get(url: str, tries: int = 4) -> bytes:
    for k in range(tries):
        try:
            with urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=60) as r:
                return r.read()
        except (urllib.error.URLError, TimeoutError) as e:
            if k == tries - 1:
                raise SystemExit(f"{url}: {type(e).__name__}: {e}")
            time.sleep(2 ** k)
    raise AssertionError


def index(url: str) -> list[str]:
    p = Links()
    p.feed(get(url).decode("utf-8", "replace"))
    return p.hrefs


def pick(numbers: list[int], stride: int) -> list[int]:
    """One frame per stride window from the take's first frame (as ingest_netflix_title_1_5.pick_frames)."""
    have = sorted(set(numbers))
    out, i = [], 0
    for start in range(have[0], have[-1] + 1, stride) if have else ():
        while i < len(have) and have[i] < start:
            i += 1
        if i < len(have) and have[i] < start + stride:
            out.append(have[i])
    return out


def plan(root: str, stride: int, full: bool) -> list[dict]:
    takes = []
    for d in index(root):
        if not d.endswith("/"):
            continue
        take = d.rstrip("/")
        subs = index(root + d)
        sub = "linear/" if full or "linear_hd/" not in subs else "linear_hd/"
        if sub not in subs:
            print(f"  {take}: no {sub}, skipped", flush=True)
            continue
        found = {int(m.group(2)): f for f in index(root + d + sub) if (m := FRAME.match(f))}
        if not found:
            continue
        keep = pick(list(found), stride)
        takes.append({"take": take, "folder": sub.rstrip("/"), "frames_on_mirror": len(found),
                      "files": [root + d + sub + found[n] for n in keep]})
        print(f"  {take}/{sub}: {len(keep)} of {len(found)}", flush=True)
    return takes


def fetch(url: str, dst: Path) -> int:
    if dst.is_file() and dst.stat().st_size > 0:
        return 0
    part = dst.with_suffix(dst.suffix + ".part")
    data = get(url)
    part.write_bytes(data)
    part.replace(dst)
    return len(data)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dest", type=Path, default=Path("G:/datasets/sources/tears_of_steel"))
    ap.add_argument("--stride", type=int, default=12)
    ap.add_argument("--full-res", action="store_true", help="the 4096x2160 linear/ frames, not linear_hd/")
    ap.add_argument("--budget-gb", type=float, default=60.0)
    ap.add_argument("--plan", action="store_true", help="list takes and frames, download nothing")
    a = ap.parse_args(argv)
    takes, root = None, None
    for m in MIRRORS:
        try:
            takes, root = plan(m, a.stride, a.full_res), m
            break
        except SystemExit as e:
            print(f"mirror {m} failed: {e}", flush=True)
    if not takes:
        raise SystemExit("no mirror answered with any take")
    n = sum(len(t["files"]) for t in takes)
    print(f"{len(takes)} takes, {n} frames (every {a.stride}th, {a.stride / 24:.2f} s) from {root}")
    if a.plan:
        return 0
    a.dest.mkdir(parents=True, exist_ok=True)
    prov = {"title": "tears_of_steel", "licence": "CC BY 3.0", "attribution": "(CC) Blender Foundation | mango.blender.org",
            "licence_url": "https://creativecommons.org/licenses/by/3.0/", "source": root, "camera": "Sony F65",
            "encoding": "linear OpenEXR half float decoded from F65 raw (README: 4k linear Open EXR files decoded from the raw mxf)",
            "fps": 24.0, "stride": a.stride, "note": "actors keep personality rights: training only, never published",
            "fetched": time.strftime("%Y-%m-%d"), "takes": takes}
    (a.dest / "PROVENANCE.json").write_text(json.dumps(prov, indent=1) + "\n", encoding="utf-8")
    got, budget = 0, a.budget_gb * 1e9
    for t in takes:
        d = a.dest / t["take"]
        d.mkdir(exist_ok=True)
        for u in t["files"]:
            got += fetch(u, d / u.rsplit("/", 1)[1])
            if got > budget:
                print(f"budget of {a.budget_gb} GB reached: stop (run again with a larger --budget-gb to go on)")
                return 0
        print(f"  {t['take']}: done ({got / 1e9:.1f} GB this run)", flush=True)
    print("all takes fetched")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
