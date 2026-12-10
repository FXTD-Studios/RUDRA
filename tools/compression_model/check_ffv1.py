"""Is this machine's ffmpeg lossless with FFV1? (step 25: the do-nothing copy came back changed)

Decodes one test encode to 10-bit 4:2:0, writes it with each lossless setting below, reads it back and compares every
frame's checksum with the source decode. Any "CHANGED" line means that setting is not lossless on this build.

  python tools/compression_model/check_ffv1.py --data G:/rudra_training/ccm_1_5b
"""
from __future__ import annotations

import argparse
import glob
import hashlib
import os
import subprocess
import sys

SETTINGS = {
    "ffv1 -level 3 (what evaluate.py and build_data.py write)": ["-c:v", "ffv1", "-level", "3"],
    "ffv1 -level 3 -slices 4": ["-c:v", "ffv1", "-level", "3", "-slices", "4"],
    "ffv1 -level 3 -slices 24": ["-c:v", "ffv1", "-level", "3", "-slices", "24"],
    "ffv1 -level 1": ["-c:v", "ffv1", "-level", "1"],
    "rawvideo in .nut": ["-c:v", "rawvideo"],
    "utvideo": ["-c:v", "utvideo"],
}


def frames(path: str, extra: list[str] | None = None) -> list[str]:
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", path] + (extra or []) + ["-f", "rawvideo", "-pix_fmt", "yuv420p10le", "-"],
                         stdout=subprocess.PIPE, check=True).stdout
    return [hashlib.md5(raw[i:i + FRAME]).hexdigest() for i in range(0, len(raw) - FRAME + 1, FRAME)]


def main() -> int:
    global FRAME
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", required=True)
    a = ap.parse_args()
    ref = sorted(glob.glob(os.path.join(a.data, "test", "*", "ref.mkv")))[0]
    enc = os.path.join(os.path.dirname(ref), "x264_crf20.mp4")
    p = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height",
                        "-of", "csv=p=0", enc], stdout=subprocess.PIPE, text=True, check=True)
    w, h = map(int, p.stdout.strip().split(",")[:2])
    FRAME = (w * h + 2 * (w // 2) * (h // 2)) * 2
    print(subprocess.run(["ffmpeg", "-version"], stdout=subprocess.PIPE, text=True).stdout.splitlines()[0])
    print("source:", enc, f"{w}x{h}")
    src = frames(enc)
    tmp = os.path.join(a.data, "_ffv1_check")
    os.makedirs(tmp, exist_ok=True)
    bad = 0
    for name, args in SETTINGS.items():
        out = os.path.join(tmp, "t" + str(abs(hash(name)) % 10 ** 6) + (".nut" if "rawvideo" in args else ".mkv"))
        r = subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", enc, "-pix_fmt", "yuv420p10le"] + args + [out],
                           stderr=subprocess.PIPE, text=True)
        if r.returncode:
            print(f"  {name}: could not write ({r.stderr.strip()[-120:]})")
            continue
        got = frames(out)
        diff = sum(x != y for x, y in zip(src, got)) + abs(len(src) - len(got))
        bad += diff > 0
        print(f"  {name}: {'lossless' if diff == 0 else f'CHANGED ({diff} of {len(src)} frames)'}")
        os.remove(out)
    os.rmdir(tmp)
    print("\nAll lossless." if not bad else "\nSome settings are not lossless on this build (see above).")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
