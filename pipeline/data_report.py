#!/usr/bin/env python3
"""1.5 Step 8's gate: what a training set is made of, and whether it is enough to train on.

    python pipeline/data_report.py G:\\datasets\\corpora\\corpus_v5\\sdr_hdr_manifest.jsonl [more manifests] \\
        --gate configs/data_gate_1_5.json --tags-cache reports/content_tags_1_5.jsonl \\
        --report reports/data_report_1_5.md

Per set: records, shots (scene_id), video shots and the source hours they cover (a shot's length is its
`shot_frames`, else the span of its frame numbers, at its `fps`, else 24), cameras (the record's `camera`,
else its source), the SDR curves and paths (real paths, i.e. ACES through OCIO, BT.2390, vendor LUTs and real
grades, against the stand-in curves), codecs, licences (pipeline/licences.py), the largest scene's share,
and content: skies, lamps, windows, faces, night (pipeline/content_tags.py: rules on the SDR, heuristic; a
shot has a tag when any of its tagged frames has it). Tagging reads up to --frames-per-shot frames of each
shot (default 3) and is cached, so a long set can be tagged over several runs (--tag-limit per run).
`--path-map 'G:\\=/mnt/g/'` rewrites the manifests' paths for another machine.
"""
from __future__ import annotations

import argparse
import json
import re
import statistics
import sys
from collections import Counter, defaultdict
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from pipeline import content_tags  # noqa: E402
from pipeline.licences import classify  # noqa: E402

REAL_PATH_PREFIXES = ("aces1", "aces2", "aces1.3", "aces2.1", "bt2390", "lut:", "real", "resolve")
STANDIN_CURVES = ("aces", "hable", "reinhard", "agx", "camera_log", "clip")   # "aces" here is the Narkowicz fit
DEFAULT_FPS = 24.0


def _meta_of(sdr_path: str) -> dict:
    """The frame's meta JSON beside it (render_hdri_moves.py: sdr/x.png -> meta/x.json), {} when none."""
    p = Path(sdr_path)
    m = p.parent.parent / "meta" / (p.stem + ".json")
    try:
        return json.loads(m.read_text(encoding="utf-8")) if m.is_file() else {}
    except (OSError, json.JSONDecodeError):
        return {}


GATE_NOT_MET = 3


def take_of(clip_id: str) -> str:
    """A clip's take, without its frame window (PR #109 review): "room:0-8:1" and "room:1-9:1" are windows of one
    sequence, so both give "room". The last field (the clip's own number) and any "a-b" frame range are dropped."""
    parts = str(clip_id or "").split(":")
    if len(parts) > 1:
        parts = parts[:-1]
    return ":".join(x for x in parts if not re.fullmatch(r"\d+-\d+", x))


def load(paths: list[str], maps=()) -> list[dict]:
    """Pair manifests (one record per pair) and video manifests (one per clip: its frames become records, each
    with the recipe from its meta JSON when there is one); a frame shared by overlapping clips counts once."""
    rows, seen = [], set()
    for p in paths:
        with open(p, encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if not line:
                    continue
                r = json.loads(line)
                if "sdr_frames" in r and "sdr_path" not in r:
                    nums = r.get("frame_numbers") or list(range(len(r["sdr_frames"])))
                    for sdr, num in zip(r["sdr_frames"], nums):
                        if sdr in seen:
                            continue
                        seen.add(sdr)
                        meta = _meta_of(remap(sdr, list(maps)))
                        rows.append({"asset_id": Path(sdr).stem, "scene_id": r["scene_id"], "split": r.get("split", "train"),
                                     "sdr_path": sdr, "is_video": True, "frame_index": int(num),
                                     "source_take": take_of(r.get("clip_id", "")) if meta.get("clip") is None
                                     else f"clip{meta['clip']}",
                                     "sdr_render": meta.get("sdr_render"), "peak_nits": meta.get("peak_nits", 0.0),
                                     "source_path": meta.get("source", ""), "_manifest": Path(p).parent.name})
                    continue
                r["_manifest"] = Path(p).parent.name
                rows.append(r)
    return rows


def curve_of(r: dict) -> str:
    """The SDR's path in one word: a real grade, an OCIO family, a mix:v2 path, or a mix:v1 curve."""
    if str(r.get("sdr_kind", "")).lower() in ("real", "graded", "real_grade"):
        return "real"
    rec = r.get("sdr_render") or {}
    if not rec and not r.get("sdr_curve") and str(r.get("_manifest", "")).find("moves") >= 0:
        return "aces"   # render_hdri_moves.py before 1.5: the Narkowicz fit
    if isinstance(rec, dict):
        if rec.get("path"):
            return str(rec["path"])
        if rec.get("family"):
            return str(rec["family"])
    return str(r.get("sdr_curve") or rec.get("curve") or "aces")


def is_real_path(c: str) -> bool:
    return c.startswith(REAL_PATH_PREFIXES) and c not in STANDIN_CURVES


def camera_of(r: dict) -> str:
    cam = str(r.get("camera") or "").strip()
    if cam:
        for sep in (" (", ","):
            cam = cam.split(sep)[0]
        return cam.strip()
    return "source: " + classify(r)["source"]


def shot_key(r: dict) -> str:
    """A shot: the scene and, when the scene holds several takes (HdM's scenes do), the take."""
    take = r.get("source_take") or r.get("shot") or ""
    return f"{r['scene_id']}::{take}" if take else str(r["scene_id"])


def is_video(r: dict) -> bool:
    """From moving footage: a video record, or a frame of a shot (FXTD's frames carry shot_frames)."""
    return bool(r.get("is_video")) or int(r.get("shot_frames") or 0) > 1


def fps_of(rs: list[dict]) -> float:
    for r in rs:
        if r.get("fps"):
            return float(r["fps"])
    m = re.search(r"(\d{2,3}(?:\.\d+)?)\s*fps", str(rs[0].get("scene_id", "")), re.I) or \
        re.search(r"\d+k(\d{2})(\d{2})p", str(rs[0].get("scene_id", "")), re.I)   # "DCI4k2398p" -> 23.98
    if m and m.lastindex == 2:
        return float(f"{m.group(1)}.{m.group(2)}")
    return float(m.group(1)) if m else DEFAULT_FPS


def shot_hours(rows: list[dict]) -> tuple[float, int]:
    by_shot: dict[str, list[dict]] = defaultdict(list)
    for r in rows:
        if is_video(r):
            by_shot[shot_key(r)].append(r)
    total = 0.0
    for shot, rs in by_shot.items():
        n = max((int(r.get("shot_frames") or 0) for r in rs), default=0)
        if n <= 0:
            idx = [int(r["frame_index"]) for r in rs if r.get("frame_index") is not None]
            n = (max(idx) - min(idx) + 1) if idx else len(rs)
        total += n / fps_of(rs)
    return total / 3600.0, len(by_shot)


def remap(path: str, maps: list[tuple[str, str]]) -> str:
    p = str(path)
    for a, b in maps:
        if p.lower().startswith(a.lower()):
            p = b + p[len(a):]
            break
    return p.replace("\\", "/") if maps else p


def tag_rows(rows: list[dict], cache_path: Path | None, maps, frames_per_shot: int, limit: int | None) -> dict:
    """{sdr_path: tags} for up to frames_per_shot frames of each shot (cached)."""
    cache: dict[str, dict] = {}
    if cache_path and cache_path.is_file():
        for line in cache_path.read_text(encoding="utf-8").splitlines():
            if line.strip():
                e = json.loads(line)
                if e.get("version") == content_tags.TAGS_VERSION and "error" not in (e.get("tags") or {}):
                    cache[e["sdr_path"]] = e["tags"]   # a failed read is tried again (PR #109 review)
    by_shot: dict[str, list[dict]] = defaultdict(list)
    for r in rows:
        by_shot[shot_key(r)].append(r)
    want = []
    for shot, rs in sorted(by_shot.items()):
        rs = sorted(rs, key=lambda r: (int(r.get("frame_index") or 0), r.get("sdr_path", "")))
        k = min(frames_per_shot, len(rs))
        picks = [rs[int(round(i * (len(rs) - 1) / max(k - 1, 1)))] for i in range(k)] if k else []
        want += [r["sdr_path"] for r in picks]
    todo = [p for p in dict.fromkeys(want) if p not in cache]
    if limit is not None:
        todo = todo[:limit]
    out = open(cache_path, "a", encoding="utf-8") if cache_path else None
    try:
        for p in todo:
            try:
                tags = content_tags.tag_file(remap(p, maps))
            except (FileNotFoundError, OSError) as e:
                tags = {"error": str(e)}
            cache[p] = tags
            if out:
                out.write(json.dumps({"version": content_tags.TAGS_VERSION, "sdr_path": p, "tags": tags}) + "\n")
                out.flush()
    finally:
        if out:
            out.close()
    return {p: cache[p] for p in want if p in cache}


def summarise(rows: list[dict], tags: dict) -> dict:
    n = len(rows)
    shots = Counter(shot_key(r) for r in rows)
    scenes = Counter(r["scene_id"] for r in rows)
    hours, video_shots = shot_hours(rows)
    curves = Counter(curve_of(r) for r in rows)
    real = sum(c for k, c in curves.items() if is_real_path(k))
    lic = [classify(r) for r in rows]
    commercial = sum(1 for x in lic if x["commercial_ok"])
    cams = Counter(camera_of(r) for r in rows)
    def codec(r: dict) -> str:
        rec = r.get("sdr_render") or {}
        return str(r.get("sdr_codec") or rec.get("codec") or (rec.get("damage") or {}).get("codec") or "none")
    codecs = Counter(codec(r) for r in rows)
    shot_tags: dict[str, Counter] = defaultdict(Counter)
    tagged_shots: set[str] = set()
    rec_tags, rec_tagged, errors = Counter(), 0, 0
    path_shot = {r["sdr_path"]: shot_key(r) for r in rows}
    measured = {t: False for t in content_tags.TAGS}
    for p, t in tags.items():
        if "error" in t:
            errors += 1
            continue
        rec_tagged += 1
        tagged_shots.add(path_shot[p])
        for tag in content_tags.TAGS:
            if t.get(tag) is not None:
                measured[tag] = True
            if t.get(tag):
                rec_tags[tag] += 1
                shot_tags[path_shot[p]][tag] += 1
    content = {}
    for tag in content_tags.TAGS:
        with_tag = sum(1 for s in tagged_shots if shot_tags[s][tag])
        content[tag] = {"measured": measured[tag], "shots": with_tag,
                        "shot_share": with_tag / len(tagged_shots) if tagged_shots else 0.0,
                        "frame_share": rec_tags[tag] / rec_tagged if rec_tagged else 0.0}
    peaks = [float(r.get("peak_nits") or 0) for r in rows]
    return {
        "records": n, "shots": len(shots), "video_shots": video_shots, "still_shots": len(shots) - video_shots,
        "video_hours": hours, "splits": dict(Counter(r.get("split", "?") for r in rows)),
        "scenes": len(scenes),
        "largest_scene": scenes.most_common(1)[0] if scenes else ("", 0),
        "largest_scene_share": (scenes.most_common(1)[0][1] / n) if n else 0.0,
        "curves": dict(curves.most_common()), "real_path_share": real / n if n else 0.0,
        "largest_curve_share": (curves.most_common(1)[0][1] / n) if n else 0.0,
        "codecs": dict(codecs.most_common()), "cameras": dict(cams.most_common()),
        "sources": dict(Counter(x["source"] for x in lic).most_common()),
        "commercial_share": commercial / n if n else 0.0,
        "manifests": dict(Counter(r["_manifest"] for r in rows)),
        "median_peak_nits": statistics.median(peaks) if peaks else 0.0,
        "tagged_frames": rec_tagged, "tagged_shots": len(tagged_shots), "tag_errors": errors, "content": content,
    }


def gate(s: dict, g: dict) -> list[tuple[str, bool, str]]:
    out = []

    def check(name, ok, detail):
        out.append((name, bool(ok), detail))

    if "min_video_hours" in g:
        check("video hours", s["video_hours"] >= g["min_video_hours"], f"{s['video_hours']:.2f} h (need {g['min_video_hours']})")
    if "min_shots" in g:
        check("shots", s["shots"] >= g["min_shots"], f"{s['shots']} (need {g['min_shots']})")
    if "min_video_shots" in g:
        check("video shots", s["video_shots"] >= g["min_video_shots"], f"{s['video_shots']} (need {g['min_video_shots']})")
    if "min_cameras" in g:
        real_cams = [c for c in s["cameras"] if not c.startswith("source: ")]
        check("cameras", len(real_cams) >= g["min_cameras"],
              f"{len(real_cams)} named ({', '.join(real_cams[:6]) or 'none'}; records without a camera are by source) (need {g['min_cameras']})")
    if "max_scene_record_share" in g:
        check("largest scene", s["largest_scene_share"] <= g["max_scene_record_share"],
              f"{100 * s['largest_scene_share']:.1f} % of records (limit {100 * g['max_scene_record_share']:.0f} %)")
    if "min_real_path_record_share" in g:
        check("real SDR paths", s["real_path_share"] >= g["min_real_path_record_share"],
              f"{100 * s['real_path_share']:.1f} % of records (need {100 * g['min_real_path_record_share']:.0f} %)")
    if "max_single_curve_record_share" in g:
        check("no one curve dominates", s["largest_curve_share"] <= g["max_single_curve_record_share"],
              f"largest {100 * s['largest_curve_share']:.1f} % (limit {100 * g['max_single_curve_record_share']:.0f} %)")
    if g.get("min_commercial_record_share", 0) > 0:
        check("commercial share", s["commercial_share"] >= g["min_commercial_record_share"],
              f"{100 * s['commercial_share']:.1f} %")
    # A partial share is still reported, but cannot pass if coverage is below the required
    # threshold or any sampled frame was unreadable (even in a shot with other readable frames).
    need_cov = float(g.get("min_tag_shot_coverage", 0.9))
    coverage = s["tagged_shots"] / s["shots"] if s["shots"] else 0.0
    for tag, need in (g.get("min_content_shot_share") or {}).items():
        c = s["content"].get(tag, {})
        if coverage < need_cov:
            check(f"content: {tag}", False, f"only {s['tagged_shots']} of {s['shots']} shots tagged "
                                           f"({100 * coverage:.0f} %, need {100 * need_cov:.0f} %): not judged")
        elif s["tag_errors"]:
            check(f"content: {tag}", False, f"{s['tag_errors']} unreadable frame(s): not judged")
        elif not c.get("measured"):
            check(f"content: {tag}", False, "not measured here (no detector in this OpenCV build)" if tag == "faces" else "not measured")
        else:
            check(f"content: {tag}", c["shot_share"] >= need,
                  f"{100 * c['shot_share']:.1f} % of {s['tagged_shots']} tagged shots (need {100 * need:.0f} %)")
    return out


def _table(d: dict, n: int, limit: int = 12) -> list[str]:
    rows = [f"| {k} | {v} | {100 * v / n:.1f} % |" for k, v in list(d.items())[:limit]]
    if len(d) > limit:
        rows.append(f"| ({len(d) - limit} more) | | |")
    return ["| | records | share |", "|---|---|---|", *rows]


def render(s: dict, checks: list, title: str) -> str:
    n = max(s["records"], 1)
    L = [f"# {title}", ""]
    if checks:
        passed = all(ok for _, ok, _ in checks)
        L += [f"**Gate: {'PASS' if passed else 'NOT YET'}** ({sum(ok for _, ok, _ in checks)} of {len(checks)})", "",
              "| check | result | detail |", "|---|---|---|"]
        L += [f"| {name} | {'pass' if ok else 'FAIL'} | {d} |" for name, ok, d in checks]
        L.append("")
    L += ["## Size", "",
          f"- {s['records']} records from {', '.join(f'{k} ({v})' for k, v in s['manifests'].items())}",
          f"- {s['shots']} shots ({s['scenes']} scenes): {s['video_shots']} video, {s['still_shots']} still",
          f"- {s['video_hours']:.2f} hours of source footage in the video shots (each shot's span at its fps: the record's, "
          f"else the scene name's, else {DEFAULT_FPS:.0f})",
          f"- splits: {s['splits']}",
          f"- largest scene: {100 * s['largest_scene_share']:.1f} % of records ({s['largest_scene'][0]})",
          f"- median peak: {s['median_peak_nits']:.0f} nits", "",
          "## SDR curves and paths", "", f"Real paths: {100 * s['real_path_share']:.1f} % of records.", "",
          *_table(s["curves"], n), "", "## Codecs", "", *_table(s["codecs"], n), "",
          "## Cameras", "", *_table(s["cameras"], n), "",
          "## Sources and licences", "", f"Commercial-OK (pipeline/licences.py screening, not clearance): "
          f"{100 * s['commercial_share']:.1f} % of records.", "", *_table(s["sources"], n), "",
          "## Content (heuristic, pipeline/content_tags.py)", "",
          f"{s['tagged_frames']} frames of {s['tagged_shots']} shots tagged ({s['tag_errors']} unreadable).", "",
          "| tag | shots | share of tagged shots | share of tagged frames |", "|---|---|---|---|"]
    names = {"night": "night / low-key"}
    for tag, c in s["content"].items():
        if c["measured"]:
            L.append(f"| {names.get(tag, tag)} | {c['shots']} | {100 * c['shot_share']:.1f} % | {100 * c['frame_share']:.1f} % |")
        else:
            L.append(f"| {names.get(tag, tag)} | not measured | | |")
    return "\n".join(L) + "\n"


def contact_sheet(tags: dict, maps, out: str, per_tag: int = 8, seed: int = 0) -> None:
    """One row per tag of frames the rules gave it (and a row of frames with no tag): to spot-check the rules."""
    import random

    import cv2
    import numpy as np
    rnd = random.Random(seed)
    rows = []
    groups = [(t, [p for p, v in tags.items() if v.get(t)]) for t in content_tags.TAGS]
    groups.append(("none", [p for p, v in tags.items() if "error" not in v and not any(v.get(t) for t in content_tags.TAGS)]))
    cell_w, cell_h = 192, 108
    for tag, paths in groups:
        picks = rnd.sample(paths, min(per_tag, len(paths)))
        cells = []
        for p in picks:
            img = cv2.imread(remap(p, maps), cv2.IMREAD_COLOR)
            cells.append(np.zeros((cell_h, cell_w, 3), np.uint8) if img is None
                         else cv2.resize(img, (cell_w, cell_h), interpolation=cv2.INTER_AREA))
        cells += [np.zeros((cell_h, cell_w, 3), np.uint8)] * (per_tag - len(cells))
        label = np.zeros((cell_h, 110, 3), np.uint8)
        cv2.putText(label, tag, (6, 60), cv2.FONT_HERSHEY_SIMPLEX, 0.7, (255, 255, 255), 2)
        rows.append(np.hstack([label, *cells]))
    Path(out).parent.mkdir(parents=True, exist_ok=True)
    cv2.imwrite(out, np.vstack(rows))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("manifests", nargs="+")
    ap.add_argument("--gate", default=None, help="a gate JSON (configs/data_gate_1_5.json)")
    ap.add_argument("--tags-cache", default=None)
    ap.add_argument("--frames-per-shot", type=int, default=3)
    ap.add_argument("--tag-limit", type=int, default=None, help="tag at most this many new frames this run")
    ap.add_argument("--no-tags", action="store_true")
    ap.add_argument("--path-map", action="append", default=[], help="FROM=TO, e.g. 'G:\\=/mnt/g/'")
    ap.add_argument("--split", default=None, help="only this split (train / val / test)")
    ap.add_argument("--report", default=None)
    ap.add_argument("--json", default=None)
    ap.add_argument("--title", default="RUDRA 1.5 data report (Step 8)")
    ap.add_argument("--sheet", default=None, help="write a contact sheet PNG of tagged frames (to spot-check the rules)")
    a = ap.parse_args(argv)
    maps = [tuple(m.split("=", 1)) for m in a.path_map]
    rows = load(a.manifests, maps)
    if a.split:
        rows = [r for r in rows if r.get("split") == a.split]
    tags = {} if a.no_tags else tag_rows(rows, Path(a.tags_cache) if a.tags_cache else None, maps, a.frames_per_shot, a.tag_limit)
    s = summarise(rows, tags)
    if a.sheet:
        contact_sheet(tags, maps, a.sheet)
    checks = gate(s, json.loads(Path(a.gate).read_text(encoding="utf-8"))) if a.gate else []
    text = render(s, checks, a.title)
    print(text)
    if a.report:
        Path(a.report).parent.mkdir(parents=True, exist_ok=True)
        Path(a.report).write_text(text, encoding="utf-8")
    if a.json:
        Path(a.json).write_text(json.dumps({"summary": s, "gate": checks}, indent=1, default=str), encoding="utf-8")
    # PR #109 review: a gate not met is exit 3, so a crash (Python's exit 1) is never read as a gate result.
    return 0 if all(ok for _, ok, _ in checks) else GATE_NOT_MET


if __name__ == "__main__":
    raise SystemExit(main())
