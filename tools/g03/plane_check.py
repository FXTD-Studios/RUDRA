"""Offline paired plane substitutions for the corrected G03 dark excerpt."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

from lossless_check import digest
from preencode import g, sample_masks, score


def run(root, fmt, masks):
    key = "m480_hd"
    paths = {label: root/"proxy"/f"{key}.{fmt}_{label}.mp4"
             for label in ("exact", "plain_tagged")}
    results = {}
    for label, path in paths.items():
        g.validate_delivery(g.probe(path), key, fmt)
        baseline = json.loads(path.with_suffix(".json").read_text())
        if label == "exact" and digest(path) != baseline["digest"]:
            raise ValueError("Reference bytes changed")
        results[label] = score(path, masks, fmt)
        if any(baseline[k] != v for k, v in results[label].items()):
            raise ValueError("Control mismatch")
    for label, (y, uv) in (("exact_y", paths.values()), ("exact_uv", reversed(paths.values()))):
        with tempfile.TemporaryDirectory() as tmp:
            hybrid = Path(tmp)/"hybrid.nut"
            subprocess.run(["ffmpeg", "-v", "error", "-xerror", "-i", y, "-i", uv,
                            "-filter_complex", "[0:v][1:v]mergeplanes=0x001112:format=yuv420p10le",
                            "-c:v", "rawvideo", "-threads", "2", "-fps_mode", "passthrough", hybrid],
                           env=g.b0.cli_env(), check=True)
            if g.probe(hybrid)["pix_fmt"] != "yuv420p10le":
                raise ValueError("Unexpected format")
            results[label] = score(hybrid, masks, fmt)
    print(fmt, results, flush=True)
    (root/f"{key}.{fmt}.planes.json").write_text(json.dumps(results, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    args = parser.parse_args()
    master = args.root/"m480_hd.master.mkv"
    g.validate_native(master, "m480_hd", "master")
    masks = sample_masks(master)
    for fmt in ("hdr10", "hlg"):
        run(args.root, fmt, masks)
