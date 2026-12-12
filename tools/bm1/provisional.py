"""BM1, step 3: a PROVISIONAL test set from the least-used units on disk, until the category shoot gives a frozen one.

Picks every Poly Haven, ambientCG and FXTD unit that no manifest in G:/datasets/corpora puts in a `train` split
(configs/benchmark_hdr_v1/source_usage.json), leaving out:
- the two ambientCG skies never used at all: they are kept for the frozen test;
- HdM (academic licence), Netflix (all used), and units T1 or T2 used on 12 Dec.

Its frames are stills: no consecutive frames exist for these units, so it can't serve temporal measures.

Every input gets a SHA-256. FXTD files are listed by hash and corpus hash only. Their paths, which carry project
names, go to tmp/bm1_provisional_paths.local.json (gitignored), and a run finds its files through that map.

    python tools/bm1/provisional.py [--per-unit 24] [--budget 160]   # resumable: hashes are cached in tmp/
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
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "bm1"))
import usage as U  # noqa: E402

CORPORA = U.CORPORA
OUT = REPO / "configs" / "benchmark_hdr_v1" / "provisional_test.jsonl"
CACHE = REPO / "tmp" / "bm1_hash_cache.json"
PATHS = REPO / "tmp" / "bm1_provisional_paths.local.json"
# Never named by a manifest. 048A's sibling capture 048B is in train, so only 113 is fresh as a scene; both stay out.
KEEP_FOR_FROZEN = {"ambientcg:dayenvironmenthdri113", "ambientcg:eveningskyhdri048a"}


def local(p: str, corpus_dir: Path) -> Path | None:
    if not p:
        return None
    q = p.replace("\\", "/")
    m = re.match(r"^[A-Za-z]:/datasets/corpora/(.*)$", q)
    if m:
        return CORPORA / m.group(1)
    if not re.match(r"^[A-Za-z]:/|^/", q):
        return corpus_dir / q
    return None


def sha(path: Path, cache: dict) -> str | None:
    key = str(path)
    st = path.stat()
    c = cache.get(key)
    if c and c["size"] == st.st_size and c["mtime"] == int(st.st_mtime):
        return c["sha256"]
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    cache[key] = {"size": st.st_size, "mtime": int(st.st_mtime), "sha256": h.hexdigest()}
    return cache[key]["sha256"]


def registry() -> dict:
    reg = {}
    regp = REPO / "configs" / "benchmark_hdr_v1" / "registry.jsonl"
    if regp.exists():
        for line in open(regp, encoding="utf-8"):
            r = json.loads(line)
            reg[r["scene"]] = r
    return reg


def median(xs: list[float]) -> float | None:
    xs = sorted(xs)
    return None if not xs else (xs[len(xs) // 2] if len(xs) % 2 else 0.5 * (xs[len(xs) // 2 - 1] + xs[len(xs) // 2]))


def tags_for(k: str, m: dict, reg: dict) -> tuple[list[str], float | None, float | None]:
    """Registry tags where the registry has the unit; otherwise the registry's measured rule on manifest fields."""
    sc, pk = median(m["sc"]), median(m["pk"])
    r = reg.get(k)
    if r:
        tags = set(r.get("tags_from_names", [])) | set(r.get("tags_measured", []))
        sc = r.get("sdr_clipped_fraction_median", sc)
        pk = r.get("peak_nits_median", pk)
    else:
        tags = set()
    if sc is not None and sc >= 0.05:                       # registry.py's heavy_clipping rule
        tags.add("heavy_clipping")
    return sorted(tags), sc, pk


def pick_units(usage: dict) -> list[str]:
    reg = registry()
    out = []
    for k, v in sorted(usage["units"].items()):
        fam = k.split(":")[0]
        if v["ever_trained"] or fam not in ("polyhaven", "ambientcg", "fxtd") or k in KEEP_FOR_FROZEN:
            continue
        if any(x.startswith("t_series") for x in reg.get(k, {}).get("used", [])):
            continue
        out.append(k)
    return out


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--per-unit", type=int, default=24, help="HDR frames kept per unit, spread over its frames")
    ap.add_argument("--budget", type=float, default=160)
    a = ap.parse_args(argv)
    usage = json.load(open(REPO / "configs" / "benchmark_hdr_v1" / "source_usage.json", encoding="utf-8"))
    units = pick_units(usage)
    reg = registry()
    pairs = collections.defaultdict(dict)      # unit -> hdr path -> {sdr paths}
    meta = {}
    for f in sorted(glob.glob(str(CORPORA / "*" / "*.jsonl"))) + sorted(glob.glob(str(CORPORA / "*" / "*" / "*.jsonl"))):
        if re.search(U.SKIP, f):
            continue
        cdir = Path(f).parent
        for line in open(f, encoding="utf-8"):
            try:
                d = json.loads(line)
            except ValueError:
                continue
            if not isinstance(d, dict) or "scene_id" not in d:
                continue
            k = U.unit(d)
            if k not in units:
                continue
            hp = local(str(d.get("hdr_path") or ""), cdir)
            sp = local(str(d.get("sdr_path") or ""), cdir)
            if hp is None or not hp.exists():
                continue
            entry = pairs[k].setdefault(str(hp), set())
            if sp is not None and sp.exists():
                entry.add(str(sp))
            meta.setdefault(k, {"licence": d.get("licence_licence"), "commercial_ok": d.get("commercial_ok"), "sc": [], "pk": []})
            for field, key in (("sdr_clipped_fraction", "sc"), ("peak_nits", "pk")):
                try:
                    meta[k][key].append(float(d[field]))
                except (KeyError, TypeError, ValueError):
                    pass
    cache = json.load(open(CACHE)) if CACHE.exists() else {}
    t0 = time.time()
    shots, path_map = [], {}
    for k in units:
        hdrs = sorted(pairs.get(k, {}))
        if not hdrs:
            continue
        step = max(1, len(hdrs) // a.per_unit)
        keep = hdrs[::step][:a.per_unit]
        own = k.startswith("fxtd:")
        frames = []
        for hp in keep:
            sdrs = sorted(pairs[k][hp])
            fr = {"hdr_sha256": sha(Path(hp), cache), "sdr_sha256": [sha(Path(s), cache) for s in sdrs]}
            if own:
                for p in [hp, *sdrs]:
                    path_map[cache[p]["sha256"]] = p
                fr["corpus"] = "corpus:" + U.h(Path(hp).relative_to(CORPORA).parts[0])
            else:
                fr["hdr"] = str(Path(hp).relative_to(CORPORA))
                fr["sdr"] = [str(Path(s).relative_to(CORPORA)) for s in sdrs]
            frames.append(fr)
            if time.time() - t0 > a.budget:
                json.dump(cache, open(CACHE, "w"))
                print("budget reached while hashing: run again (hashes are cached)")
                return 3
        u = usage["units"][k]
        tags, sc, pk = tags_for(k, meta[k], reg)
        shots.append({"shot": k, "family": k.split(":")[0], "status": "provisional: seen in aggregate, not frozen-grade",
                      "licence": meta[k]["licence"], "commercial_ok": meta[k]["commercial_ok"],
                      "uses": u["splits"], "kind": "stills", "temporal_measures": "not covered (no consecutive frames)",
                      "hdr_frames_available": len(hdrs), "sdr_clipped_fraction_median": sc, "peak_nits_median": pk,
                      "tags": tags, "frames": frames})
    json.dump(cache, open(CACHE, "w"))
    PATHS.write_text(json.dumps(path_map, indent=0), encoding="utf-8")
    if OUT.exists():
        print(f"{OUT} exists: not overwritten", file=sys.stderr)
        return 1
    OUT.write_text("".join(json.dumps(s) + "\n" for s in shots), encoding="utf-8")
    print(f"{len(shots)} shots, {sum(len(s['frames']) for s in shots)} HDR frames, "
          f"{sum(len(f['sdr_sha256']) for s in shots for f in s['frames'])} SDR files; {dict(collections.Counter(s['family'] for s in shots))}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
