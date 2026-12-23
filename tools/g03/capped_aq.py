"""G03 diagnostic: isolate capped rate control on the verified 10-bit feed."""
from concurrent.futures import ThreadPoolExecutor
import argparse
import json
from pathlib import Path

import dither_trial as trial
from preencode import g, sample_masks, score
from lossless_check import digest
from undithered import encode_feed

SETTINGS = {"crf0": "", "dark_aq": ":aq-mode=3",
            "uniform": ":aq-mode=0:cutree=0:psy-rd=0:psy-rdoq=0"}


def run(root, key, fmt, masks):
    master = root/(key+".master.mkv")
    meta = json.loads(Path(str(master)+".json").read_text())
    out = root/"proxy"
    feed = out/f"{key}.{fmt}_exact.mp4"
    if digest(feed) != json.loads(feed.with_suffix(".json").read_text())["digest"]:
        raise ValueError("Source bytes changed")
    for label, extra in SETTINGS.items():
        path = out/f"{key}.{fmt}_{label}.mp4"
        args = trial.arguments(fmt, "fixed", path, g.probe(master)["rate"], meta["max_cll"], meta["max_fall"])
        args[args.index("-crf")+1] = "0"
        args[args.index("-x265-params")+1] += (
            ":vbv-maxrate=38000:vbv-bufsize=10000:level-idc=4.1:high-tier=1"+extra)
        encode_feed(feed, args, path)
        info = g.probe(path)
        g.validate_delivery(info, key, fmt)
        result = dict(proxy=True, arm=label, format=fmt, level=info["level"]/30,
                      **g.bitrate(info["packets"]), **score(path, masks, fmt))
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
