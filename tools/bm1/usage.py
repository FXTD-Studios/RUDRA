"""BM1, step 2: how every source unit has been used, across ALL manifests in G:/datasets/corpora (about 110 files in
about 70 corpora), not only rudra_1_5_mix2.

A unit is what freshness depends on: a Poly Haven HDRI or an ambientCG asset (by name), a Netflix Open Content title,
an FXTD project, an HdM clip. Units are matched by name across the corpora's different scene-id formats. FXTD
projects, HdM clips and unrecognised sources are written as hashes, and an FXTD unit's corpora are not listed, so no
project or shot name is written.

    python tools/bm1/usage.py [--out configs/benchmark_hdr_v1/source_usage.json]
"""
from __future__ import annotations

import argparse
import collections
import glob
import hashlib
import json
import os
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
CORPORA = Path(os.path.expanduser("~/mnt/corpora"))
SKIP = r"pairs_index|source_inventory|_frames|qc_results|early_loader"
TITLES = ("meridian", "nocturne", "sparks", "cosmos", "chimera", "sol_levante", "sollevante", "el_fuente", "elfuente")
OWN = ("fxtd", "z_", "lab")   # the owner's camera sources, by their generic prefixes
# ...and by project prefixes kept as (length, sha256[:12]) pairs, so no project name is written here
OWN_HASHED = ((8, "a9576371d22e"), (6, "aec2a3dd2ad5"), (10, "8af8ff351d6f"), (7, "c5b3f81a7961"), (4, "eb7ef44dec56"))


def h(s: str) -> str:
    return hashlib.sha256(s.encode()).hexdigest()[:12]


def unit(d: dict) -> str:
    sid = str(d.get("scene_id", ""))
    src = str(d.get("source_id") or d.get("licence_source") or "").lower()
    low, hp = sid.lower(), str(d.get("hdr_path", "")).lower().replace("\\", "/")
    if "polyhaven" in src or "poly haven" in src or low.startswith(("ph:", "polyhaven:", "tif:", "exr:")) \
            or "/polyhaven::" in low:
        n = re.split(r"::|:", sid)[-1].split("/")[-1]
        return "polyhaven:" + re.sub(r"_(1k|2k|4k|8k|16k)$", "", n.lower())
    if low.startswith("acg") or "ambientcg" in src or "ambientcg" in hp:
        n = re.split(r"[:/]", sid)[-1] if ":" in sid else sid
        return "ambientcg:" + re.sub(r"_(1k|2k|4k|8k)", "", n.lower())
    for t in TITLES:
        if t in low or t in src or t in hp:
            return "netflix:" + {"sollevante": "sol_levante", "elfuente": "el_fuente"}.get(t, t)
    if "hdm" in src or "hdm-hfr" in low or "/hdm" in hp:
        return "hdm:" + h(sid)
    if low.startswith("fxtd_") or src.startswith(OWN) or any(h(src[:n]) == x for n, x in OWN_HASHED):
        if low.startswith("fxtd_z_"):
            proj = "z_" + low.split("_")[2]
        elif low.startswith("fxtd_"):
            proj = low[5:].split("_")[0]
        else:
            proj = src
        return "fxtd:" + h(proj)
    if "tears_of_steel" in low or "tears_of_steel" in src:
        return "tears_of_steel"
    return "other:" + h(src + "|" + sid.split(":")[0])


def collect() -> dict:
    files = [f for f in sorted(glob.glob(str(CORPORA / "*" / "*.jsonl"))) + sorted(glob.glob(str(CORPORA / "*" / "*" / "*.jsonl")))
             if not re.search(SKIP, f)]
    use = collections.defaultdict(lambda: collections.defaultdict(set))
    rows = collections.Counter()
    for f in files:
        corpus = Path(f).relative_to(CORPORA).parts[0]
        pending = "NOT_FOR_TRAINING" in f
        with open(f, encoding="utf-8") as fh:
            for line in fh:
                try:
                    d = json.loads(line)
                except ValueError:
                    continue
                if not isinstance(d, dict) or "scene_id" not in d:
                    continue
                u = unit(d)
                use[u][("pending:" if pending else "") + str(d.get("split"))].add(corpus)
                rows[u] += 1
    out = {}
    for u, m in use.items():
        own = u.startswith(("fxtd:", "other:"))
        out[u] = {"rows": rows[u], "splits": {s: (len(c) if own else sorted(c)) for s, c in sorted(m.items())},
                  "ever_trained": "train" in m}
    return {"manifests": len(files), "units": out}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default=str(REPO / "configs" / "benchmark_hdr_v1" / "source_usage.json"))
    a = ap.parse_args(argv)
    res = collect()
    out = Path(a.out)
    if out.exists():
        print(f"{out} exists: not overwritten", file=sys.stderr)
        return 1
    out.write_text(json.dumps(res, indent=1, sort_keys=True), encoding="utf-8")
    fam = collections.Counter(u.split(":")[0] for u in res["units"])
    fresh = collections.Counter(u.split(":")[0] for u, v in res["units"].items() if not v["ever_trained"])
    print(f"{res['manifests']} manifests, {len(res['units'])} units {dict(fam)}; never trained {dict(fresh)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
