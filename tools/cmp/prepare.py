"""CMP, step 1: the head-to-head's source clips, made once from BM1's competitor scenes, hashed, before any tool runs.

    python tools/cmp/prepare.py --manifest G:/datasets/corpora/rudra_bm1_ambientcg_moves_20261212/bm1_fresh_manifest.jsonl \
        --out G:/datasets/cmp_1_5

For every clip of a scene in configs/benchmark_hdr_v1/fresh_split.json's "competitor" list, the SDR frames become
- <clip>.mov: ProRes 422 HQ, 10-bit 4:2:2, BT.709 tags, 24 fps (for the tools that take a mastering file), and
- <clip>.mp4: H.264 High, CRF 12, 8-bit 4:2:0, BT.709 tags, 24 fps (for the tools that take a web upload).
cmp_clips.json lists each clip with its scene, frames, the HDR truth's frames and the SHA-256 of both movies, and an
empty results/<tool>/ folder per tool (tool_a .. tool_d, RUDRA as rudra). The tools' real names stay out of the
repository: the run sheet that maps them is kept beside the clips. Refuses to write into a --out that holds anything.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SPLIT = REPO / "configs" / "benchmark_hdr_v1" / "fresh_split.json"
TOOLS = ("tool_a", "tool_b", "tool_c", "tool_d", "rudra")
FPS = 24
TAGS = ["-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", "-color_range", "tv"]


def scene_of(record: dict, scenes: list[str]) -> str | None:
    """The panorama a clip came from: the longest competitor scene name its sequence starts with."""
    seq = str(record.get("scene_id", "")).replace("\\", "/")
    seq = seq.rsplit(":", 1)[-1].rsplit("/", 1)[-1]   # "tif:DayEnvironmentHDRI001" -> "DayEnvironmentHDRI001"
    hits = [s for s in scenes if seq == s or seq.startswith(s + "_")]
    return max(hits, key=len) if hits else None


def encode(frames: list[str], out: Path, kind: str) -> None:
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False, encoding="utf-8") as f:
        for p in frames:
            f.write(f"file '{Path(p).as_posix()}'\nduration {1 / FPS:.6f}\n")
        lst = f.name
    codec = (["-c:v", "prores_ks", "-profile:v", "3", "-pix_fmt", "yuv422p10le"] if kind == "mov" else
             ["-c:v", "libx264", "-profile:v", "high", "-crf", "12", "-pix_fmt", "yuv420p", "-movflags", "+faststart"])
    cmd = ["ffmpeg", "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", lst, "-r", str(FPS),
           "-vf", "scale=out_color_matrix=bt709:out_range=tv", *codec, *TAGS, str(out)]
    subprocess.run(cmd, check=True)
    Path(lst).unlink()


def sha(p: Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--manifest", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    a = ap.parse_args(argv)
    scenes = json.loads(SPLIT.read_text(encoding="utf-8"))["competitor"]
    if not a.manifest.is_file():
        print(f"No manifest at {a.manifest}: run tmp\\BM1_FRESH_1_5.ps1 to the end first (its step 4 writes it).",
              file=sys.stderr)
        return 2
    if a.out.exists() and any(a.out.iterdir()):
        print(f"{a.out} is not empty: not written into", file=sys.stderr)
        return 1
    a.out.mkdir(parents=True, exist_ok=True)
    clips = []
    for line in a.manifest.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        r = json.loads(line)
        s = scene_of(r, scenes)
        if not s:
            continue
        name = f"cmp_{len(clips):02d}"
        for kind in ("mov", "mp4"):
            encode(r["sdr_frames"], a.out / f"{name}.{kind}", kind)
        clips.append({"clip": name, "scene": s, "clip_id": r.get("clip_id"), "frames": len(r["sdr_frames"]),
                      "sdr_frames": r["sdr_frames"], "hdr_frames": r["hdr_frames"],
                      "mov_sha256": sha(a.out / f"{name}.mov"), "mp4_sha256": sha(a.out / f"{name}.mp4")})
        print(name, s, len(r["sdr_frames"]), "frames")
    for t in TOOLS:
        (a.out / "results" / t).mkdir(parents=True)
    (a.out / "cmp_clips.json").write_text(json.dumps({"fps": FPS, "split": str(SPLIT.relative_to(REPO)).replace("\\", "/"),
                                                      "split_sha256": sha(SPLIT), "tools": TOOLS, "clips": clips},
                                                     indent=1) + "\n", encoding="utf-8")
    print(f"{len(clips)} clips in {a.out}")
    return 0 if clips else 1


if __name__ == "__main__":
    sys.exit(main())
