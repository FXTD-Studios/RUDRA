"""Validate G03 lossless excerpts against continuous decode from a prior seek."""
from pathlib import Path
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import subprocess

import long_check as check


def hashes(args):
    data = subprocess.check_output(["ffmpeg", "-v", "error", "-xerror", *args, "-map", "0:v:0",
                                    "-pix_fmt", "yuv420p", "-fps_mode", "passthrough",
                                    "-f", "framehash", "-"], env=check.b0.cli_env(), text=True)
    return [line.split(",")[-1].strip() for line in data.splitlines() if not line.startswith("#")]


def verify(source, root, archive, item):
    key, path = item
    size = key.split("_")[1]
    check.validate_excerpt(path, size)
    start = int(key[1:4])
    scale = check.SIZES[size]
    filters = ["-vf", f"scale={scale}:flags=lanczos:in_color_matrix=bt709:out_color_matrix=bt709:in_range=tv:out_range=tv"] if scale else []
    expected = hashes(["-ss", str(start-1), "-i", source, "-ss", "1", "-frames:v", "300", *filters])
    actual = hashes(["-i", path])
    if actual != expected or len(actual) != check.FRAME_COUNT:
        raise ValueError((key, len(actual), len(expected), actual[:1], expected[:1]))
    result = dict(key=key, matched=len(actual), first=actual[0], last=actual[-1])
    if archive:
        old = hashes(["-i", archive/path.name])
        result.update(archived=len(old), identical_prefix=old == actual[:len(old)])
    print(result, flush=True)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("root", type=Path)
    parser.add_argument("--archive", type=Path)
    args = parser.parse_args()
    with ThreadPoolExecutor(max_workers=2) as pool:
        results = list(pool.map(lambda item: verify(args.source, args.root, args.archive, item),
                                check.sources(args.root)))
    (args.root/"preparation.json").write_text(json.dumps(results, indent=2))
