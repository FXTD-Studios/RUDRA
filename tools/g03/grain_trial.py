"""G03 test for x265 temporal quantizer stability on a shared 10-bit source."""
import argparse
import json
from pathlib import Path

import dither_trial as trial
from delivery_bands import measure
from lossless_check import digest
from preencode import g
from undithered import encode_feed


def run(root, fmt):
    key = "m480_hd"
    master = root/f"{key}.master.mkv"
    g.validate_native(master, key, "master")
    meta = json.loads(Path(str(master)+".json").read_text())
    feed = root/"proxy"/f"{key}.{fmt}_exact.mp4"
    g.validate_delivery(g.probe(feed), key, fmt)
    if digest(feed) != json.loads(feed.with_suffix(".json").read_text())["digest"]:
        raise ValueError("Reference bytes changed")
    controls = [json.loads((root/f"{key}.{fmt}_{label}.bands.json").read_text())
                for label in ("native", "plain_tagged")]
    path = root/"proxy"/f"{key}.{fmt}_grain.mp4"
    args = trial.arguments(fmt, "fixed", path, g.probe(master)["rate"], meta["max_cll"], meta["max_fall"])
    index = args.index("-crf")
    args[index:index] = ["-tune", "grain"]
    args[args.index("-x265-params")+1] += ":vbv-maxrate=38000:vbv-bufsize=10000:level-idc=4.1:high-tier=1"
    encode_feed(feed, args, path)
    info = g.probe(path)
    g.validate_delivery(info, key, fmt)
    stats = measure(master, path, fmt)
    if any(stats["totals"][::2] != c["totals"][::2] for c in controls):
        raise ValueError("Support changed")
    result = dict(proxy=True, format=fmt, tier=info["tier"], level=info["level"]/30,
                  **g.bitrate(info["packets"]), **stats)
    path.with_suffix(".json").write_text(json.dumps(result, indent=2))
    print({k:v for k,v in result.items() if k not in ("frames","bins")}, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    args = parser.parse_args()
    for fmt in ("hlg", "hdr10"):
        run(args.root, fmt)
