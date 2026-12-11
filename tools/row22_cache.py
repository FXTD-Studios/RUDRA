#!/usr/bin/env python3
"""1.5 checklist row 22 (gap 2), part 1: the small cache the trim-pass model is designed and trained from.
Registration: configs/experiments/row22_trim_pass_1_5.json. CPU only; resumable; never reads Meridian or Sol Levante.

  train   The 1.5 training split's HDR (the row 11 manifests in rudra_1_5_mix2; Cosmos Laundromat left out: its real
          trim pass is the validation title), one shot at a time: every HDR frame of the shot read at 256 px wide
          (cv2.INTER_AREA), linear BT.2020 in nits; the shot's trim-pass anchors from every pixel of every frame
          (pipeline/trim_pass.anchors_of); up to 3 frames spread over the shot kept (first, middle, last), float16.
          No SDR is made here: the emulated trim passes are drawn from these frames later, so a style is never fixed
          into the data. Poly Haven stills: at most --max-stills (by a hash of the asset id).
  dev     The real development pairs (configs/compare_set_realsdr_dev_1_5.json: Cosmos Laundromat, Nocturne, Sparks),
          every frame of the set at 256 px: the SDR's video codes as the app reads them (tools/step20_realsdr.read)
          and the HDR master in BT.2020 nits, with the shot's anchors.

Output (--out, default G:\\rudra_training\\row22_cache): train_w<k>_<nnnn>.npz chunks and index_w<k>.jsonl lines,
dev_<shot>.npz. About 1 to 1.5 GB in all; the tool stops first if the drive has under 3 GB free.

    python tools/row22_cache.py dev   [--out DIR] [--path-map G:\\=/mnt/g/] [--budget SECONDS]
    python tools/row22_cache.py train [--out DIR] [--workers 4] [--max-stills 800] [--path-map ...] [--budget SECONDS]
"""
from __future__ import annotations

import argparse
import json
import shutil
import sys
import time
import zlib
from collections import defaultdict
from multiprocessing import Pool
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))
from pipeline import trim_pass as tp  # noqa: E402

MIX = "G:\\datasets\\corpora\\rudra_1_5_mix2"
OUT = "G:\\rudra_training\\row22_cache"
WIDTH = tp.ANCHOR_WIDTH
KEEP = 3
CHUNK = 48
HELD_OUT = ("meridian", "sol levante", "sol_levante")
VALIDATION = ("cosmos",)
M709_2020 = np.array([[0.6274, 0.3293, 0.0433], [0.0691, 0.9195, 0.0114], [0.0164, 0.0880, 0.8956]], np.float32)
W2020 = np.array([0.2627, 0.6780, 0.0593], np.float32)
# (manifest under MIX, source, HDR stored in BT.2020?) as training/step10_data.py and tools/step16_source_curve.py read them;
# Tears of Steel came through pipeline/ingest_fxtd_footage.py, which stores BT.2020 as for FXTD's own plates.
MANIFESTS = [
    ("moves\\video_manifest_split.jsonl", "moves", False),
    ("fxtd_camera\\sdr_hdr_manifest.jsonl", "fxtd", True),
    ("tears_of_steel\\sdr_hdr_manifest.jsonl", "tears_of_steel", True),
    ("netflix_open_manifest.jsonl", "netflix", True),
    ("netflix_open_sparks_manifest.jsonl", "netflix", True),
    ("netflix_open_chimera_manifest.jsonl", "netflix", True),
    ("netflix_open_chimera_more_manifest.jsonl", "netflix", True),
    ("netflix_open_chimera5994_manifest.jsonl", "netflix", True),
    ("polyhaven_stills_manifest.jsonl", "stills", False),
]
MAPS: list = []


def P(p: str) -> str:
    s = str(p)
    for a, b in MAPS:
        if s.lower().startswith(a.lower()):
            return (b + s[len(a):]).replace("\\", "/")
    return s


def _blocked(r: dict, source: str) -> str | None:
    """Netflix titles only (a Poly Haven name may hold any word): the held-out titles and the validation title."""
    if source != "netflix":
        return None
    t = " ".join(str(r.get(k) or "") for k in ("title", "asset_id", "scene_id")).lower()
    if any(h in t for h in HELD_OUT):
        return "held out"
    if any(v in t for v in VALIDATION):
        return "validation title"
    return None


def train_shots(max_stills: int) -> list[dict]:
    """[{shot, source, rec2020, hdr: [paths in frame order]}] for the training split, held-out and validation titles out."""
    shots: dict[str, dict] = {}
    stills = []
    for rel, source, rec2020 in MANIFESTS:
        path = Path(P(MIX)).joinpath(*rel.split("\\"))
        if not path.is_file():
            if "chimera5994" in rel:
                continue                      # optional (row 16: only once its download is in)
            raise SystemExit(f"missing manifest {path}")
        for line in path.read_text(encoding="utf-8").splitlines():
            if not line.strip():
                continue
            r = json.loads(line)
            if r.get("split", "train") != "train" or r.get("excluded") or _blocked(r, source):
                continue
            if "hdr_frames" in r:            # a video manifest: one clip is one shot
                shots[f"{source}:{r['clip_id']}"] = {"shot": f"{source}:{r['clip_id']}", "source": source,
                                                     "rec2020": rec2020, "hdr": list(r["hdr_frames"])}
                continue
            if source == "stills":
                stills.append({"shot": f"stills:{r['asset_id']}", "source": source, "rec2020": rec2020,
                               "hdr": [r["hdr_path"]]})
                continue
            key = f"{source}:{r.get('title') or ''}:{r.get('scene_id')}:{r.get('shot') or ''}"
            s = shots.setdefault(key, {"shot": key, "source": source, "rec2020": rec2020, "hdr": [], "_idx": []})
            s["hdr"].append(r["hdr_path"])
            s["_idx"].append(int(r.get("frame_index") or len(s["_idx"])))
    for s in shots.values():
        if "_idx" in s:
            s["hdr"] = [h for _, h in sorted(zip(s.pop("_idx"), s["hdr"]))]
    stills.sort(key=lambda s: zlib.crc32(s["shot"].encode()))
    return sorted(shots.values(), key=lambda s: s["shot"]) + stills[:max_stills]


_STORE: dict = {}


def read_hdr(path: str, rec2020: bool):
    import cv2
    from pipeline.hdr_io import HDRStorage, decode_hdr_u16
    p = Path(P(path))
    raw = cv2.imread(str(p), cv2.IMREAD_UNCHANGED)
    if raw is None:
        return None
    root = p.parent.parent
    if root not in _STORE:
        cfg = root / "_ingest_config.json"
        if not cfg.is_file():
            cfg = root.parent / "_ingest_config.json"
        _STORE[root] = HDRStorage.from_dict(json.loads(cfg.read_text(encoding="utf-8"))["storage"])
    lin = decode_hdr_u16(raw[..., ::-1], _STORE[root]).astype(np.float32)
    h, w = lin.shape[:2]
    lin = cv2.resize(lin, (WIDTH, max(1, round(h * WIDTH / w))), interpolation=cv2.INTER_AREA)
    if not rec2020:
        lin = lin @ M709_2020.T
    return np.maximum(lin, 0.0) * 203.0                  # BT.2020 nits, as the scorers read the truth


def spread(n: int, k: int = KEEP) -> list[int]:
    if n <= k:
        return list(range(n))
    return sorted({round(i * (n - 1) / (k - 1)) for i in range(k)})


def _free_gb(path: Path) -> float:
    p = path
    while not p.exists():
        p = p.parent
    return shutil.disk_usage(p).free / 1e9


def _work(args) -> int:
    k, shots, out, budget, maps = args
    import cv2
    cv2.setNumThreads(1)
    MAPS[:] = maps
    out = Path(out)
    idx_path = out / f"index_w{k}.jsonl"
    done = set()
    for f in out.glob("index_w*.jsonl"):
        done |= {json.loads(l)["shot"] for l in f.read_text(encoding="utf-8").splitlines() if l.strip()}
    todo = [s for s in shots if s["shot"] not in done]
    n_chunks = len(list(out.glob(f"train_w{k}_*.npz")))
    t0 = time.time()
    batch, rows = {}, []

    def flush():
        nonlocal batch, rows, n_chunks
        if not rows:
            return
        name = f"train_w{k}_{n_chunks:04d}.npz"
        tmp = out / (name + ".tmp.npz")
        np.savez_compressed(tmp, **batch)
        tmp.replace(out / name)
        with idx_path.open("a", encoding="utf-8") as f:
            for r in rows:
                f.write(json.dumps({**r, "chunk": name}) + "\n")
        n_chunks += 1
        batch, rows = {}, []

    left = 0
    for s in todo:
        if budget and time.time() - t0 > budget:
            left += 1
            continue
        frames, lums, bad = [], [], 0
        for h in s["hdr"]:
            x = read_hdr(h, s["rec2020"])
            if x is None:
                bad += 1
                continue
            frames.append(x)
            lums.append(x @ W2020)
        row = {"shot": s["shot"], "source": s["source"], "frames_read": len(frames), "unreadable": bad}
        if frames:
            keep = spread(len(frames))
            row.update(anchors=list(tp.anchors_of(lums)), kept=len(keep),
                       kept_paths=[s["hdr"][i] for i in keep] if not bad else None, key=f"s{len(rows):03d}")
            for j, i in enumerate(keep):
                batch[f"{row['key']}_f{j}"] = frames[i].astype(np.float16)
        rows.append(row)
        if len(rows) >= CHUNK:
            flush()
    flush()
    return left


def cmd_train(a) -> int:
    out = Path(P(a.out))
    out.mkdir(parents=True, exist_ok=True)
    if _free_gb(out) < 3.0:
        sys.exit(f"{out}: under 3 GB free; free some space or pass --out on another drive")
    shots = train_shots(a.max_stills)
    by = defaultdict(int)
    for s in shots:
        by[s["source"]] += 1
    print(f"training shots: {len(shots)} {dict(by)}", flush=True)
    parts = [[s for s in shots if zlib.crc32(s["shot"].encode()) % a.workers == k] for k in range(a.workers)]
    jobs = [(k, parts[k], str(out), a.budget, list(MAPS)) for k in range(a.workers)]
    if a.workers == 1:
        left = [_work(jobs[0])]
    else:
        with Pool(a.workers) as pool:
            left = pool.map(_work, jobs)
    n = sum(1 for f in out.glob("index_w*.jsonl") for l in f.read_text(encoding="utf-8").splitlines() if l.strip())
    print(f"cached {n} of {len(shots)} shots" + (f"; {sum(left)} left: run again" if sum(left) else ""), flush=True)
    return 3 if sum(left) else 0


def cmd_dev(a) -> int:
    import cv2
    import step16_source_curve as s16
    import step20_realsdr as rs
    cv2.setNumThreads(1)
    s16.MAPS[:] = list(MAPS)
    rs.WIDTH = WIDTH
    out = Path(P(a.out))
    out.mkdir(parents=True, exist_ok=True)
    if _free_gb(out) < 3.0:
        sys.exit(f"{out}: under 3 GB free; free some space or pass --out on another drive")
    items = json.loads((REPO / "configs" / "compare_set_realsdr_dev_1_5.json").read_text(encoding="utf-8"))["items"]
    if {i["title"] for i in items} - {"Cosmos Laundromat", "Nocturne", "Sparks"}:
        sys.exit("the development set holds another title: stop and look into it before going on")
    shots = defaultdict(list)
    for it in items:
        shots[f"{it['title']}:{it['shot']}"].append(it)
    t0, left = time.time(), 0
    for shot, its in sorted(shots.items()):
        path = out / f"dev_{shot.replace(' ', '_').replace(':', '_')}.npz"
        if path.exists():
            continue
        if a.budget and time.time() - t0 > a.budget:
            left += 1
            continue
        codes, hdr, ids = [], [], []
        for it in sorted(its, key=lambda i: i["frame_index"]):
            fr = rs.read(it)
            if fr is None:
                continue
            codes.append(fr[0].astype(np.float16))
            hdr.append(fr[1].astype(np.float16))
            ids.append(it["asset_id"])
        anchors = tp.anchors_of([h.astype(np.float32) @ W2020 for h in hdr])
        tmp = path.with_suffix(".tmp.npz")
        np.savez_compressed(tmp, shot=shot, ids=np.array(ids), codes=np.stack(codes), hdr=np.stack(hdr),
                            anchors=np.array(anchors))
        tmp.replace(path)
        print(f"{shot}: {len(ids)} frames {time.time() - t0:.0f}s", flush=True)
    print(f"dev: {left} shots left: run again" if left else "dev: all shots cached", flush=True)
    return 3 if left else 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("train", "dev"))
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--max-stills", type=int, default=800)
    ap.add_argument("--path-map", action="append", default=[])
    ap.add_argument("--budget", type=float, default=0.0)
    a = ap.parse_args(argv)
    MAPS[:] = [tuple(m.split("=", 1)) for m in a.path_map]
    return {"train": cmd_train, "dev": cmd_dev}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
