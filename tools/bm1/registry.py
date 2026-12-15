"""BM1, step 1: a registry of every scene RUDRA holds with HDR truth, and what each has already been used for.

The benchmark's splits are by scene (RUDRA_HDR_BENCHMARK_SPEC.md, section 4). Before a scene can go into a frozen test
split it must never have been trained on, gated on, or looked at as held-out data. This reads every manifest in
rudra_1_5_mix2 and records, per scene: source, licence, what truth and footage it has, every split it is in, how it
has been used, measured clipping, and category tags taken from names and metadata only (tags from looking at the
pictures come later, per split).

FXTD camera scenes are identified by a hash of their scene id: no project or shot name is written anywhere.

    python tools/bm1/registry.py [--out configs/benchmark_hdr_v1/registry.jsonl]
"""
from __future__ import annotations

import argparse
import collections
import hashlib
import json
import math
import os
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
MIX = Path(os.path.expanduser("~/mnt/rudra_1_5_mix2"))

CATEGORIES = ("daylight_exterior", "sunset_sun", "night_exterior", "neon", "practical_lights", "faces_skin", "fire",
              "water", "glass_reflections", "metal", "fast_camera", "moving_subjects", "ai_generated", "archival",
              "heavy_clipping", "dark_scene")

# Words in a Poly Haven HDRI's name, and what they say about it. Names only: a tag from a name is a hint, marked so.
NAME_TAGS = [
    (r"sunset|sunrise|dusk|dawn|golden|evening|afternoon_sun|sun_", "sunset_sun"),
    (r"night|moon|midnight|starry|dark", "night_exterior"),
    (r"neon", "neon"),
    (r"studio|lamp|lights?|interior|room|hall|lounge|church|chapel|cathedral|garage|workshop|office|bar|cafe|"
     r"restaurant|museum|warehouse|hangar|tunnel|station|metro|kitchen|bathroom|bedroom|corridor|lobby|theater|"
     r"theatre|cinema|shop|store|gym|library|loft|attic|basement", "practical_lights"),
    (r"water|river|lake|sea|beach|harbou?r|pier|fountain|canal|bay|ocean|port|pond|waterfall|creek|shore|dock",
     "water"),
    (r"fire|fireplace|campfire|bonfire", "fire"),
    (r"glass|window|greenhouse|conservatory", "glass_reflections"),
    (r"metal|steel|industrial|factory|machine|car_|yaris|auto", "metal"),
]
INTERIOR = r"studio|interior|room|hall|lounge|church|chapel|cathedral|garage|workshop|office|museum|warehouse|" \
           r"hangar|kitchen|bathroom|bedroom|corridor|lobby|theater|theatre|cinema|shop|store|gym|library|loft|attic|" \
           r"basement|cloister|vestibule|yoga|motel"

TITLE_TAGS = {   # Netflix Open Content titles, from what each film is (a hint until the shots are looked at)
    "meridian": ["night_exterior", "faces_skin", "practical_lights"],
    "nocturne": ["night_exterior", "faces_skin", "practical_lights"],
    "sparks": ["fire", "practical_lights", "metal", "faces_skin", "moving_subjects"],
    "chimera": ["daylight_exterior", "moving_subjects", "faces_skin"],
    "chimera_more": ["daylight_exterior", "moving_subjects", "faces_skin"],
    "chimera5994": ["daylight_exterior", "moving_subjects", "faces_skin"],
    "cosmos": [],   # animated CG: none of the categories describes it
}


def load(p: Path) -> list[dict]:
    return [json.loads(l) for l in open(p, encoding="utf-8")] if p.exists() else []


def hdri_name(scene_id: str) -> str:
    s = scene_id.split(":", 1)[1] if ":" in scene_id else scene_id
    return re.sub(r"_(1k|2k|4k|8k|16k)$", "", s.split(":")[0])


def anon(scene_id: str) -> str:
    return "fxtd:" + hashlib.sha256(scene_id.encode()).hexdigest()[:12]


def median(v):
    v = sorted(x for x in v if x is not None and not (isinstance(x, float) and math.isnan(x)))
    return None if not v else v[len(v) // 2]


class Registry:
    def __init__(self):
        self.s: dict[str, dict] = {}

    def scene(self, key: str, **base) -> dict:
        r = self.s.get(key)
        if r is None:
            r = {"scene": key, "splits": collections.defaultdict(set), "used": set(), "frames": 0, "clips": 0,
                 "clip_lengths": set(), "clipped_fraction": [], "sdr_clipped_fraction": [], "peak_nits": [],
                 "name_tags": set(), "measured_tags": set(), "licence": set(), "commercial_ok": set(), "truth": True}
            r.update(base)
            self.s[key] = r
        return r

    def frame_rows(self, rows: list[dict], manifest: str, key_of, family: str, title_of=None):
        for x in rows:
            k = key_of(x)
            r = self.scene(k, family=family)
            r["frames"] += 1
            r["splits"][manifest].add(x.get("split", "?"))
            r["clipped_fraction"].append(x.get("clipped_fraction"))
            r["sdr_clipped_fraction"].append(x.get("sdr_clipped_fraction"))
            r["peak_nits"].append(x.get("peak_nits"))
            r["licence"].add(str(x.get("licence_licence", x.get("licence", "?")))[:80])
            r["commercial_ok"].add(x.get("commercial_ok"))
            if title_of:
                r["title"] = title_of(x)

    def clip_rows(self, rows: list[dict], manifest: str, key_of, family: str, title_of=None):
        for x in rows:
            k = key_of(x)
            r = self.scene(k, family=family)
            r["clips"] += 1
            r["clip_lengths"].add(len(x.get("sdr_frames", [])))
            r["splits"][manifest].add(x.get("split", "?"))
            if x.get("licence"):
                r["licence"].add(str(x["licence"])[:80])
            if title_of:
                r["title"] = title_of(x)


def build() -> dict[str, dict]:
    R = Registry()
    # Netflix Open Content, frames (HDR masters)
    for m in ("netflix_open_manifest.jsonl", "netflix_open_chimera_manifest.jsonl",
              "netflix_open_chimera_more_manifest.jsonl", "netflix_open_chimera5994_manifest.jsonl",
              "netflix_open_sparks_manifest.jsonl", "netflix_open_cosmos_manifest.jsonl"):
        R.frame_rows(load(MIX / m), m, lambda x: x["scene_id"], "netflix_open", lambda x: x["title"])
    # Netflix clips (9 consecutive frames, HDR truth)
    R.clip_rows(load(MIX / "netflix_clips" / "video_manifest.jsonl"), "netflix_clips/video_manifest.jsonl",
                lambda x: x["scene_id"], "netflix_clips", lambda x: x["title"])
    # Poly Haven HDRIs: stills and virtual camera moves share scenes (by HDRI name)
    R.frame_rows(load(MIX / "polyhaven_stills_manifest.jsonl"), "polyhaven_stills_manifest.jsonl",
                 lambda x: "polyhaven:" + hdri_name(x["scene_id"]), "polyhaven")
    moves = load(MIX / "moves" / "video_manifest_split.jsonl")
    R.clip_rows(moves, "moves/video_manifest_split.jsonl", lambda x: "polyhaven:" + hdri_name(x["scene_id"]),
                "polyhaven")
    # corpus_v4c (the 1.5 training corpus: several sources, frames)
    for m in ("corpus_v4c_capped.jsonl", "corpus_v4c_commercial.jsonl"):
        rows = load(MIX / m)
        for x in rows:
            sid = x["scene_id"]
            fam = "netflix_open" if "netflix" in sid.lower() else ("polyhaven" if "polyhaven" in sid.lower() else
                                                                   "corpus_other")
            x["_key"] = ("polyhaven:" + hdri_name(sid.split("::")[-1].split("/")[-1])) if fam == "polyhaven" else \
                ("corpus:" + hashlib.sha256(sid.encode()).hexdigest()[:12] if fam == "corpus_other" else sid)
            x["_fam"] = fam
        for fam in ("netflix_open", "polyhaven", "corpus_other"):
            R.frame_rows([x for x in rows if x["_fam"] == fam], m, lambda x: x["_key"], fam)
    # FXTD camera (owner's footage): anonymised
    R.frame_rows(load(MIX / "fxtd_camera" / "sdr_hdr_manifest.jsonl"), "fxtd_camera/sdr_hdr_manifest.jsonl",
                 lambda x: anon(x["scene_id"]), "fxtd_camera")

    # how each scene has been used (sources: configs/experiments and this session's T-series reports)
    spent_gated = {k for k, r in R.s.items() if "netflix_open_manifest.jsonl" in r["splits"]
                   and "test" in r["splits"]["netflix_open_manifest.jsonl"]}                       # Meridian, Step 9
    moves_split = {"polyhaven:" + hdri_name(x["scene_id"]): x["split"] for x in moves}
    for k, r in R.s.items():
        labels = {lab for v in r["splits"].values() for lab in v}
        if "train" in labels:
            r["used"].add("trained")
        if "val" in labels:
            r["used"].add("val_seen")
        if k in spent_gated:
            r["used"].add("gated_test")
        if moves_split.get(k) == "test":
            r["used"].add("reported_heldout")       # Steps 10, 13, 14, 16 (reported) and the 26b/26c test pool
            r["used"].add("gated_test")
        if r["family"] == "polyhaven" and "test" in r["splits"].get("polyhaven_stills_manifest.jsonl", set()):
            r["used"].add("reported_heldout")       # Step 16: detection on the manifests' test splits
        if moves_split.get(k) == "val":
            r["used"].add("t_series_dev")           # T1 (Step 24 val composites) and T2's dev and v1 score, 12 Dec
        if "test" in labels and not r["used"] & {"gated_test", "reported_heldout"}:
            r["used"].add("test_label_unknown_use")  # a manifest calls it test; whether it was scored is unrecorded
    try:
        sys.path.insert(0, str(REPO / "tools" / "t2_validity"))
        import movers as mv
        for c in mv.t2b_score_clips() + mv.t2c_score_clips():
            R.s.get("polyhaven:" + hdri_name(c["scene_id"]), {}).get("used", set()).add("t_series_score")
        for sc in mv.t1e_score_scenes():
            R.s.get("polyhaven:" + hdri_name(sc), {}).get("used", set()).add("t_series_score")
    except Exception as e:  # noqa: BLE001
        print(f"note: T-series score sets not marked ({e})", file=sys.stderr)

    # tags from names, titles and measurements
    for k, r in R.s.items():
        name = k.split(":", 1)[1] if r["family"] == "polyhaven" else ""
        for pat, tag in NAME_TAGS:
            if name and re.search(pat, name):
                r["name_tags"].add(tag)
        if name and not re.search(INTERIOR, name) and not r["name_tags"] & {"night_exterior", "sunset_sun"}:
            r["name_tags"].add("daylight_exterior")
        if r["family"] in ("netflix_open", "netflix_clips"):
            for t in TITLE_TAGS.get(r.get("title", ""), []):
                r["name_tags"].add(t)
        sc = median(r["sdr_clipped_fraction"])
        if sc is not None and sc >= 0.05:
            r["measured_tags"].add("heavy_clipping")
        if r["family"] == "polyhaven" and moves_split.get(k):
            r["measured_tags"].add("camera_moves_only")       # virtual moves: no moving subjects, no parallax
    return R.s


def finish(r: dict) -> dict:
    return {"scene": r["scene"], "family": r["family"], "title": r.get("title"),
            "licence": sorted(r["licence"]), "commercial_ok": sorted(str(x) for x in r["commercial_ok"]),
            "truth": r["truth"], "frames": r["frames"], "clips": r["clips"], "clip_lengths": sorted(r["clip_lengths"]),
            "splits": {m: sorted(v) for m, v in r["splits"].items()}, "used": sorted(r["used"]),
            "sdr_clipped_fraction_median": median(r["sdr_clipped_fraction"]),
            "peak_nits_median": median(r["peak_nits"]),
            "tags_from_names": sorted(r["name_tags"]), "tags_measured": sorted(r["measured_tags"])}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default=str(REPO / "configs" / "benchmark_hdr_v1" / "registry.jsonl"))
    a = ap.parse_args(argv)
    rows = [finish(r) for r in build().values()]
    rows.sort(key=lambda r: (r["family"], r["scene"]))
    out = Path(a.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    if out.exists():
        print(f"{out} exists: not overwritten (write elsewhere with --out)", file=sys.stderr)
        return 1
    out.write_text("".join(json.dumps(r) + "\n" for r in rows), encoding="utf-8")
    fam = collections.Counter(r["family"] for r in rows)
    fresh = [r for r in rows if not set(r["used"]) - {"t_series_dev"} and "t_series_dev" not in r["used"]]
    print(f"{len(rows)} scenes: {dict(fam)}; never used for anything: {len(fresh)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
