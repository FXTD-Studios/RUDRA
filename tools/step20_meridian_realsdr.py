#!/usr/bin/env python3
"""1.5 checklist row 18, second part: real SDR for every Meridian shot. Netflix's SDR encode of Meridian
(TechblogAssets/Meridian/encodes/Meridian_3840x2160_5994fps_SDR.mp4, CC BY 4.0, 43,093 frames) is the same edit as the
HDR TIFFs (43,093 frames): checked 5 Dec 2026 against the aom real-SDR pairs, frame N of the encode matches absolute
frame N (mean difference 1.4-2.1 codes at offset 0, 4-9 codes one frame off). This takes the encode's frame at every
Meridian HDR frame RUDRA holds (every 30th, 1,437 frames, 143 shots) as 960-wide 8-bit video codes, beside the HDR
truth the mix already has (rudra_1_5_mix2/netflix_open/hdr), and freezes the set.

    python tools/step20_meridian_realsdr.py extract --part k/n [--budget 160]   (resumable, segments of 2,000 frames)
    python tools/step20_meridian_realsdr.py freeze  -> configs/compare_set_realsdr_meridian_1_5.json
"""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import time
from pathlib import Path

import numpy as np

ENC = Path("G:/datasets/sources/netflix_open/meridian_sdr/TechblogAssets/Meridian/encodes/Meridian_3840x2160_5994fps_SDR.mp4")
DST = Path("G:/datasets/corpora/rudra_realsdr_meridian_1_5")
MAN = Path("G:/datasets/corpora/rudra_1_5_mix2/netflix_open_manifest.jsonl")
REPO = Path(__file__).resolve().parents[1]
FPS, STRIDE, N, SEG, W, H = 60000 / 1001, 30, 43093, 2000, 960, 540


def remap(p: Path, maps) -> Path:
    s = str(p)
    for a, b in maps:
        if s.lower().replace("\\", "/").startswith(a.lower().replace("\\", "/")):
            return Path(b + s.replace("\\", "/")[len(a.replace("\\", "/")):])
    return p


def extract(a, maps) -> int:
    k, n = (int(v) for v in a.part.split("/"))
    enc, dst = remap(ENC, maps), remap(DST, maps)
    (dst / "sdr").mkdir(parents=True, exist_ok=True)
    t0 = time.time()
    segs = [s for i, s in enumerate(range(0, N, SEG)) if i % n == k]
    for s in segs:
        mark = dst / "sdr" / f".seg_{s:05d}.done"
        if mark.exists():
            continue
        if a.budget and time.time() - t0 > a.budget:
            print("left: run again", flush=True)
            return 3
        first = ((s + STRIDE - 1) // STRIDE) * STRIDE          # the first held frame in the segment
        want = list(range(first, min(s + SEG, N), STRIDE))
        if want:
            import cv2
            base = first - 1 if first else 0          # one frame of lead-in: an accurate seek lands on it
            cmd = ["ffmpeg", "-v", "error", "-ss", f"{base / FPS:.6f}", "-i", str(enc),
                   "-frames:v", str(want[-1] - base + 1),
                   "-vf", f"scale={W}:{H}:flags=area:in_range=tv:in_color_matrix=bt709,format=rgb24", "-f", "rawvideo", "-"]
            p = subprocess.Popen(cmd, stdout=subprocess.PIPE)
            keep, i, nb = set(want), 0, W * H * 3
            while True:                                # streamed: one frame in memory at a time
                b = p.stdout.read(nb)
                if len(b) < nb:
                    break
                f = base + i
                if f in keep:
                    cv2.imwrite(str(dst / "sdr" / f"meridian_{f:05d}.png"), np.frombuffer(b, np.uint8).reshape(H, W, 3)[..., ::-1])
                i += 1
            p.wait()
        mark.write_text("ok")
        print(f"segment {s}: {len(want)} frames", flush=True)
    print("part done", flush=True)
    return 0


def freeze(a, maps) -> int:
    rows = [json.loads(l) for l in remap(MAN, maps).read_text(encoding="utf-8").splitlines() if l.strip()]
    mer = [r for r in rows if r.get("title") == "meridian"]
    dst = remap(DST, maps)
    items = []
    for r in mer:
        f = int(r["frame_index"])
        sdr = dst / "sdr" / f"meridian_{f:05d}.png"
        if not sdr.exists():
            continue
        items.append({"asset_id": f"meridian_{f:05d}", "title": "Meridian (encode)", "shot": r["shot"], "frame_index": f,
                      "sdr_path": str(DST / "sdr" / sdr.name).replace("/", "\\"), "sdr_kind": "codes8",
                      "hdr_path": r["hdr_path"], "hdr_sha256": None})
    out = REPO / "configs" / "compare_set_realsdr_meridian_1_5.json"
    out.write_text(json.dumps({
        "name": "compare_set_realsdr_meridian_1_5", "created": time.strftime("%Y-%m-%d"),
        "purpose": "held-out REAL SDR for every Meridian shot: Netflix's SDR encode at each HDR frame RUDRA holds (checklist row 18)",
        "sdr_source": "TechblogAssets/Meridian/encodes/Meridian_3840x2160_5994fps_SDR.mp4 (H.264, limited range, BT.709 matrix), frame N = HDR frame N",
        "hdr_source": "rudra_1_5_mix2/netflix_open/hdr (the Meridian TIFFs, P3-D65 PQ -> BT.2020, log2_extended)",
        "rule": "never used to train or to choose a rule, a threshold or a model",
        "encode_sha256": None, "counts": {"frames": len(items), "shots": len({i["shot"] for i in items})}, "items": items},
        indent=1) + "\n", encoding="utf-8")
    print(f"frozen {len(items)} frames, {len({i['shot'] for i in items})} shots -> {out}")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("extract", "freeze"))
    ap.add_argument("--part", default="0/1")
    ap.add_argument("--budget", type=float, default=0.0)
    ap.add_argument("--path-map", action="append", default=[])
    a = ap.parse_args(argv)
    maps = [tuple(m.split("=", 1)) for m in a.path_map]
    return extract(a, maps) if a.cmd == "extract" else freeze(a, maps)


if __name__ == "__main__":
    raise SystemExit(main())
