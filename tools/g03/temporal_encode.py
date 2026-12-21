"""G03 amendment 6. Test temporal coding on a common undithered feed."""
import argparse
import json
from pathlib import Path
import tempfile

import dither_trial as trial
from preencode import g, sample_masks, score
from undithered import make_feed, encode_feed

SETTINGS = {"equal_qp": "", "forward": ":bframes=0", "cu_exact": ":bframes=0:cu-lossless=1"}


def run(root, key, fmt, masks):
    master = root/(key+".master.mkv")
    g.validate_native(master, key, "master")
    meta = json.loads(Path(str(master)+".json").read_text())
    out = root/"proxy"
    with tempfile.TemporaryDirectory() as tmp:
        feed = Path(tmp)/"shared.nut"
        path = out/f"{key}.{fmt}_base.mp4"
        template = trial.arguments(fmt, "fixed", path, g.probe(master)["rate"], meta["max_cll"], meta["max_fall"])
        make_feed(master, feed, template, fmt)
        if score(feed, masks, fmt) != json.loads((root/f"{key}.{fmt}.preencode.json").read_text())["yuv420p10le"]:
            raise ValueError("Changed pre-encoder feed")
        for label, extra in SETTINGS.items():
            path = out/f"{key}.{fmt}_{label}.mp4"
            args = template.copy()
            args[-1] = str(path)
            args[args.index("-crf")+1] = "8"
            args[args.index("-x265-params")+1] += (
                ":psy-rd=0:psy-rdoq=0:aq-mode=0:cutree=0:sao=0:ipratio=1:pbratio=1"
                ":vbv-maxrate=38000:vbv-bufsize=10000:level-idc=4.1:high-tier=1"+extra)
            encode_feed(feed, args, path)
            info = g.probe(path)
            g.validate_delivery(info, key, fmt)
            result = dict(proxy=True, arm=label, format=fmt, level=info["level"]/30,
                          **g.bitrate(info["packets"]), **score(path, masks, fmt))
            print(result, flush=True)
            path.with_suffix(".json").write_text(json.dumps(result, indent=2))


if __name__ == "__main__":
    from concurrent.futures import ThreadPoolExecutor
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    args = parser.parse_args()
    key = "m480_hd"
    masks = sample_masks(args.root/(key+".master.mkv"))
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(lambda fmt: run(args.root, key, fmt, masks), ("hdr10","hlg")))
