"""G03 lossless HEVC diagnostic. Verify the full decoded YUV stream."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import tempfile

import dither_trial as trial
from preencode import g, sample_masks, score
from undithered import make_feed, encode_feed


def digest(path):
    return subprocess.check_output(["ffmpeg", "-v", "error", "-xerror", "-i", path, "-map", "0:v:0",
                                    "-fps_mode", "passthrough", "-pix_fmt", "yuv420p10le",
                                    "-f", "hash", "-hash", "sha256", "-"], env=g.b0.cli_env(), text=True).strip()


def run(root, key, fmt, masks):
    master = root/(key+".master.mkv")
    g.validate_native(master, key, "master")
    meta = json.loads(Path(str(master)+".json").read_text())
    path = root/"proxy"/f"{key}.{fmt}_exact.mp4"
    with tempfile.TemporaryDirectory() as tmp:
        feed = Path(tmp)/"shared.nut"
        cmd = trial.arguments(fmt, "fixed", path, g.probe(master)["rate"], meta["max_cll"], meta["max_fall"])
        make_feed(master, feed, cmd, fmt)
        i = cmd.index("-crf")
        del cmd[i:i+2]
        cmd[cmd.index("-x265-params")+1] += ":lossless=1"
        encode_feed(feed, cmd, path)
        info = g.probe(path)
        g.validate_delivery(info, key, fmt)
        original = digest(feed)
        if original != digest(path):
            raise ValueError("YUV identity failed")
        result = dict(proxy=True, format=fmt, level=info["level"]/30, digest=original,
                      **g.bitrate(info["packets"]), **score(path, masks, fmt))
        check = json.loads((root/f"{key}.{fmt}.preencode.json").read_text())["yuv420p10le"]
        if not all(result[k] == check[k] for k in check):
            raise ValueError("Paired measurement mismatch")
        print(result, flush=True)
        path.with_suffix(".json").write_text(json.dumps(result, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    args = parser.parse_args()
    key = "m480_hd"
    masks = sample_masks(args.root/(key+".master.mkv"))
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(lambda fmt: run(args.root, key, fmt, masks), ("hdr10","hlg")))
