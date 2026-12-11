#!/usr/bin/env python3
"""1.5 Step 8: fetch more real camera footage that may be used commercially: Netflix Open Content.

Every Netflix Open Content title is published under CC BY 4.0 (opencontent.netflix.com, checked 29 Nov 2026; the
Nocturne folder carries creative-commons-attribution-4-intl-public-license.txt). FXTD already holds Sparks (ACES,
1.4 TB) and Chimera; this adds the two live-action titles it does not have, as graded HDR display masters:

  nocturne   Nocturne (2018), 120 fps, 3840x2160, P3-D65 PQ (Dolby Vision 4000-nit grade), EXR per frame,
             79,744 frames / 4.0 TB in the bucket
  meridian   Meridian (2016), 59.94 fps, UHD, P3-D65 PQ TIFF per frame, 43,093 frames / 2.1 TB

Whole titles do not fit, and neighbouring frames teach little, so each title is taken every --stride frames
(defaults: Nocturne every 60th = 0.5 s, about 1,330 frames / 66 GB; Meridian every 30th = 0.5 s, about 1,440
frames / 72 GB), which still covers every shot. Plus each title's licence and checksum files, and a provenance
record (source URL, licence, the frames taken). Resumable: a file whose size matches is skipped; a part file is
finished or restarted. Standard library only (urllib), so it runs with any Python on the PC.

    python pipeline/fetch_netflix_open_1_5.py --dest G:\\datasets\\sources\\netflix_open --titles nocturne meridian
    python pipeline/fetch_netflix_open_1_5.py --dest G:\\datasets\\sources\\netflix_open --dry-run   (sizes only)
    python pipeline/fetch_netflix_open_1_5.py --dest G:\\datasets\\sources\\netflix_open --survey reports\\netflix_open_survey.json --probe

1.5 Step 19 (5 Dec 2026): --survey lists every folder of every Open Content title (files, size, extensions, first and
last name) into a JSON and a text table, so the titles FXTD does not hold yet (Sol Levante's SDR and HDR masters,
Cosmos Laundromat, Chimera's 59.94p cut, El Fuente) are added here by their exact folders, not guessed. --probe also
fetches the middle frame of each image sequence under those titles into <dest>/_probe/survey/, so its encoding (PQ
codes or scene-linear) is read before anything large is downloaded.

Licence status in this repo: used under CC BY 4.0, as the Open Content site states (docs/LEGAL_QUESTIONS.md Q1,
decided 30 Nov 2026). Anything RUDRA shares that is made from these frames carries the Section 3(a)(1) attribution:
"<Title>, (c) Netflix, Inc., Netflix Open Content (https://opencontent.netflix.com/), CC BY 4.0
(https://creativecommons.org/licenses/by/4.0/legalcode); frames sampled and converted by FXTD Studios; provided as is,
without warranties", and nothing implying Netflix's endorsement (Section 2(a)(6)).
"""
from __future__ import annotations

import argparse
import json
import os
import re
import sys
import time
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET
from collections import defaultdict
from pathlib import Path

BUCKET = "https://s3.amazonaws.com/download.opencontent.netflix.com"
NS = "{http://s3.amazonaws.com/doc/2006-03-01/}"
TITLES = {
    "nocturne": {"prefix": "Nocturne/nocturne_120fps/s01e04/vdm/hdr/p3d65_pq/20180307_02/3840x2160/",
                 "frame_re": r"_(\d{7})\.exr$", "stride": 60,
                 "extras": ["Nocturne/creative-commons-attribution-4-intl-public-license.txt"],
                 "fps": 120.0, "encoding": "P3-D65 PQ (ST 2084), Dolby Vision 4000-nit grade", "kind": "exr"},
    "meridian": {"prefix": "Meridian/tiffs/", "frame_re": r"_(\d{5})\.tif$", "stride": 30, "extras": [],
                 "fps": 59.94, "encoding": "P3-D65 PQ (ST 2084), UHD", "kind": "tiff"},
    # 1.5 Step 19 (5 Dec 2026), from the survey reports/netflix_open_survey_2026-12-05_0442.txt. Probe frames read in
    # the VM: Chimera (both cuts) 16-bit PQ codes 0..0.94/1.0, Cosmos PQ EXR -0.06..1.04 (clipped at ingest).
    "chimera5994": {"prefix": "Chimera/tif_DCI4k5994p/", "frame_re": r"_(\d{6})\.tif$", "stride": 30,
                    "extras": ["Chimera/creative-commons-attribution-4-intl-public-license.txt"], "fps": 59.94,
                    "encoding": "P3-D65 PQ (ST 2084), DCI 4K 59.94p, 16-bit TIFF; 110,935 frames (30.9 min)", "kind": "tiff"},
    "chimera2398": {"prefix": "Chimera/tif_DCI4k2398p/", "frame_re": r"_(\d{5})\.tif$", "stride": 12,
                    "extras": ["Chimera/creative-commons-attribution-4-intl-public-license.txt"], "fps": 23.976,
                    "encoding": "P3-D65 PQ (ST 2084), DCI 4K 23.976p, 16-bit TIFF; 8,929 frames (6.2 min)", "kind": "tiff",
                    "have": "G:/datasets/sources/netflix_chimera"},   # frames 120-5536 held since Sep: not fetched again
    "cosmos": {"prefix": "CosmosLaundromat/exr/", "frame_re": r"_(\d{5})\.exr$", "stride": 12,
               "extras": ["CosmosLaundromat/creative-commons-attribution-4-intl-public-license.txt"], "fps": 24.0,
               "encoding": "P3-D65 PQ (ST 2084), 2048x858 (2.39:1), EXR; 18,192 frames (12.6 min), CG (Blender)", "kind": "exr"},
    "sol_levante_hdr10": {"prefix": "SolLevante/hdr10/", "frame_re": r"(?!)", "stride": 1,
                          "extras": ["SolLevante/creative-commons-attribution-4-intl-public-license.txt"], "fps": 24.0,
                          "encoding": "HDR10: BT.2020 PQ, UHD 24p, 1000 nits (one .mov)", "kind": "movie"},
    "sol_levante_sdr": {"prefix": "SolLevante/sdr/", "frame_re": r"(?!)", "stride": 1, "extras": [], "fps": 24.0,
                        "encoding": "Netflix's own SDR master of Sol Levante, UHD 24p (one .mov)", "kind": "movie"},
    "sparks_sdr": {"prefix": "sparks/sdr/", "frame_re": r"(?!)", "stride": 1, "extras": [], "fps": 59.94,
                   "encoding": "Netflix's own SDR master of Sparks, 4096x2160 59.94p (one .mov)", "kind": "movie"},
    "meridian_sdr": {"prefix": "TechblogAssets/Meridian/encodes/", "frame_re": r"(?!)", "stride": 1, "extras": [],
                     "fps": 59.94, "encoding": "Netflix's SDR encode of Meridian, 3840x2160 59.94p (one .mp4)", "kind": "movie"},
}
STEP19 = ("meridian_sdr", "cosmos", "chimera2398", "sol_levante_sdr", "sol_levante_hdr10", "sparks_sdr", "chimera5994")
LICENCE = {"licence": "CC BY 4.0", "licence_url": "https://creativecommons.org/licenses/by/4.0/legalcode",
           "source": "https://opencontent.netflix.com/", "checked": "2026-11-29",
           "status": "used under CC BY 4.0 with attribution (LEGAL_QUESTIONS Q1, decided 2026-11-30)"}


def list_keys(prefix: str, opener=urllib.request.urlopen):
    """(key, size) of every object under prefix (S3 ListObjectsV2, paginated)."""
    token = None
    while True:
        q = {"list-type": "2", "prefix": prefix}
        if token:
            q["continuation-token"] = token
        with opener(f"{BUCKET}/?{urllib.parse.urlencode(q)}", timeout=60) as r:
            root = ET.fromstring(r.read())
        for c in root.iter(f"{NS}Contents"):
            yield c.find(f"{NS}Key").text, int(c.find(f"{NS}Size").text)
        trunc = root.find(f"{NS}IsTruncated")
        if trunc is None or trunc.text != "true":
            return
        token = root.find(f"{NS}NextContinuationToken").text


def pick(keys, frame_re: str, stride: int):
    """Every stride-th frame by frame number (and the frames that are not numbered, e.g. checksum files)."""
    rx = re.compile(frame_re)
    frames, other = [], []
    for k, s in keys:
        if k.endswith("/"):        # a folder marker, not a file
            continue
        m = rx.search(k)
        (frames if m else other).append((int(m.group(1)) if m else -1, k, s))
    frames.sort()
    if not frames:              # a folder of whole files (a movie master): every file, as (key, size)
        return [], [(k, s) for _, k, s in other]
    first = frames[0][0]
    return [(k, s) for n, k, s in frames if (n - first) % stride == 0], [(k, s) for _, k, s in other]


def fetch(key: str, size: int, dest: Path, opener=urllib.request.urlopen, retries: int = 4) -> bool:
    out = dest / key
    if out.is_file() and out.stat().st_size == size:
        return False
    out.parent.mkdir(parents=True, exist_ok=True)
    part = out.with_name(out.name + ".part")
    url = f"{BUCKET}/{urllib.parse.quote(key)}"
    for attempt in range(retries):
        try:
            have = part.stat().st_size if part.is_file() else 0
            req = urllib.request.Request(url, headers={"Range": f"bytes={have}-"} if have else {})
            with opener(req, timeout=120) as r, open(part, "ab" if have and r.status == 206 else "wb") as f:
                while chunk := r.read(1 << 22):
                    f.write(chunk)
            if part.stat().st_size == size:
                os.replace(part, out)
                return True
        except OSError as e:
            print(f"   retry {attempt + 1} {key}: {e}", flush=True)
            time.sleep(5 * (attempt + 1))
    raise SystemExit(f"could not fetch {key}")


SURVEY_ROOTS = ("SolLevante/", "CosmosLaundromat/", "Chimera/", "ElFuente/", "sparks/", "Nocturne/", "Meridian/",
                "TechblogAssets/", "aom_test_materials/")
PROBE_ROOTS = ("SolLevante/", "CosmosLaundromat/", "Chimera/", "ElFuente/", "TechblogAssets/CosmosLaundromat/")
IMAGE_EXT = {".exr", ".tif", ".tiff", ".dpx", ".tga", ".png", ".j2k", ".jp2"}


def survey(dest: Path, out: Path, probe: bool, opener=urllib.request.urlopen) -> dict:
    """Every folder under SURVEY_ROOTS: files, bytes, extensions, first and last name. With probe, the middle frame of
    each image sequence (24 frames or more) under PROBE_ROOTS into <dest>/_probe/survey/<key>."""
    folders: dict[str, dict] = {}
    seq: dict[str, list] = defaultdict(list)
    for root in SURVEY_ROOTS:
        n = 0
        for k, s in list_keys(root, opener):
            n += 1
            d, _, name = k.rpartition("/")
            f = folders.setdefault(d, {"files": 0, "bytes": 0, "ext": {}, "first": name, "last": name})
            f["files"] += 1
            f["bytes"] += s
            e = Path(name).suffix.lower()
            f["ext"][e] = f["ext"].get(e, 0) + 1
            f["first"], f["last"] = min(f["first"], name), max(f["last"], name)
            if k.startswith(PROBE_ROOTS) and e in IMAGE_EXT:
                seq[d].append((k, s))
        print(f"{root}: {n} objects", flush=True)
    probes = []
    if probe:
        for d, ks in sorted(seq.items()):
            if len(ks) < 24:
                continue
            ks.sort()
            k, s = ks[len(ks) // 2]
            fetch(k, s, dest / "_probe" / "survey", opener)
            probes.append({"folder": d, "key": k, "bytes": s, "file": str(dest / "_probe" / "survey" / k)})
            print(f"probe: {k} ({s / 1e6:.0f} MB)", flush=True)
    res = {"bucket": BUCKET, "when": time.strftime("%Y-%m-%d %H:%M"), "roots": list(SURVEY_ROOTS),
           "folders": {d: {**f, "gb": round(f["bytes"] / 1e9, 3)} for d, f in sorted(folders.items())},
           "probes": probes}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(res, indent=1), encoding="utf-8")
    lines = []
    for d, f in sorted(folders.items()):
        ext = ", ".join(f"{e or 'none'} {c}" for e, c in sorted(f["ext"].items()))
        lines.append(f"{f['files']:>8} {f['bytes'] / 1e9:>9.2f} GB  {d}/  [{ext}]  {f['first']} .. {f['last']}")
    out.with_suffix(".txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"{len(folders)} folders, {sum(f['bytes'] for f in folders.values()) / 1e12:.2f} TB -> {out} and {out.with_suffix('.txt')}")
    return res


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dest", required=True, type=Path)
    ap.add_argument("--titles", nargs="+", default=["nocturne", "meridian"], choices=list(TITLES) + ["step19"],
                    help="titles; step19 = every title added on 5 Dec 2026, smallest first")
    ap.add_argument("--stride", type=int, default=None, help="override every title's frame stride")
    ap.add_argument("--max-gb", type=float, default=200.0, help="stop before going over this many GB in total")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--survey", type=Path, default=None, help="list every title's folders into this JSON (and .txt); no fetch")
    ap.add_argument("--probe", action="store_true", help="with --survey: the middle frame of each new image sequence")
    a = ap.parse_args(argv)
    if "step19" in a.titles:
        a.titles = [t for t in a.titles if t != "step19"] + [t for t in STEP19 if t not in a.titles]
    if a.survey:
        survey(a.dest, a.survey, a.probe)
        return 0
    total = 0
    for t in a.titles:
        cfg = TITLES[t]
        stride = a.stride or cfg["stride"]
        keys = list(list_keys(cfg["prefix"]))
        frames, other = pick(keys, cfg["frame_re"], stride)
        extras = [(k, s) for k, s in list_keys(cfg["extras"][0])] if cfg["extras"] else []
        todo = frames + other + extras
        if cfg.get("have") and Path(cfg["have"]).is_dir():
            held = {p.name for p in Path(cfg["have"]).iterdir()}
            n0 = len(todo)
            todo = [(k, sz) for k, sz in todo if k.rsplit("/", 1)[-1] not in held]
            print(f"{t}: {n0 - len(todo)} files already held in {cfg['have']}, not fetched again", flush=True)
        gb = sum(s for _, s in todo) / 1e9
        # 6 Dec 2026: what is still to come, not the whole title: a finished file (its size matches) is not counted,
        # a part file counts only its missing bytes (the space check counted 330 GB with 38 GB left).
        def left(k: str, sz: int) -> int:
            out = a.dest / t / k
            if out.is_file() and out.stat().st_size == sz:
                return 0
            part = out.with_name(out.name + ".part")
            return max(sz - (part.stat().st_size if part.is_file() else 0), 0)
        left_gb = sum(left(k, sz) for k, sz in todo) / 1e9
        print(f"{t}: {len(frames)} of {len(keys)} frames (every {stride}th), {gb:.1f} GB, {left_gb:.1f} GB still to come",
              flush=True)
        if a.dry_run:
            total += left_gb
            continue
        # 6 Dec 2026: the budget also counts only what is still to come (Sol Levante, already on disk, stopped it).
        if total + left_gb > a.max_gb:
            raise SystemExit(f"{t} would take the total to {total + left_gb:.0f} GB (over --max-gb {a.max_gb:.0f})")
        dest = a.dest / t
        dest.mkdir(parents=True, exist_ok=True)
        (dest / "PROVENANCE.json").write_text(json.dumps({
            "title": t, **LICENCE, "bucket": BUCKET, "prefix": cfg["prefix"], "stride": stride, "fps": cfg["fps"],
            "encoding": cfg["encoding"], "frames": [k for k, _ in frames],
            "attribution": f"{t.capitalize()}, (c) Netflix, Inc., Netflix Open Content (https://opencontent.netflix.com/), "
                           "CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/legalcode); frames sampled and converted "
                           "by FXTD Studios; provided as is, without warranties",
            "tool": "pipeline/fetch_netflix_open_1_5.py"}, indent=1), encoding="utf-8")
        done = 0
        for i, (k, s) in enumerate(todo):
            done += fetch(k, s, dest)
            if (i + 1) % 50 == 0:
                print(f"   {i + 1}/{len(todo)} ({done} new)", flush=True)
        total += left_gb
        print(f"{t}: done, {done} new files", flush=True)
    print(f"total {total:.1f} GB")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
