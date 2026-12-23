"""G03 HD diagnostic: encode a shared undithered 4:2:0 feed two ways."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import dither_trial as trial
from preencode import g, sample_masks, score
import numpy as np


def make_feed(master, feed, cmd, fmt, *, size=(1920,1080)):
    cmd = cmd[:cmd.index("-c:v")] + ["-c:v", "rawvideo", "-threads", "2", "-fps_mode", "passthrough", str(feed)]
    with subprocess.Popen(cmd, stdin=subprocess.PIPE, env=g.b0.cli_env()) as proc:
        for frame in g.frames(master, *size):
            code = trial.signal(frame, fmt)
            proc.stdin.write((np.clip(code,0,1)*65535 + .5).astype("<u2").tobytes())
    if proc.returncode or g.probe(feed)["pix_fmt"] != "yuv420p10le":
        raise RuntimeError(feed)


def encode_feed(feed, args, path):
    # The raw NUT container drops transfer and primaries. Restore the
    # signal labels without allowing FFmpeg to insert a conversion.
    tag = args[args.index("-color_trc")+1]
    labels = f"setparams=range=limited:color_primaries=bt2020:color_trc={tag}:colorspace=bt2020nc"
    cmd = ["ffmpeg", "-v", "error", "-xerror", "-n", "-noauto_conversion_filters",
           "-i", str(feed), "-map", "0:v:0", "-vf", labels, *args[args.index("-c:v"):]]
    with path.with_suffix(".log").open("w") as log:
        subprocess.run(cmd, stderr=log, env=g.b0.cli_env(), check=True)


def run(root, key, fmt, masks):
    master = root/(key+".master.mkv")
    g.validate_native(master, key, "master")
    meta = json.loads(Path(str(master)+".json").read_text())
    rate = g.probe(master)["rate"]
    out = root/"proxy"
    out.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        feed = Path(tmp)/"shared.nut"
        def arguments(arm, path):
            return trial.arguments(fmt, arm, path, rate, meta["max_cll"], meta["max_fall"])
        make_feed(master, feed, arguments("fixed", feed), fmt)
        baseline = score(feed, masks, fmt)
        saved = json.loads((root/f"{key}.{fmt}.preencode.json").read_text())
        if baseline != saved["yuv420p10le"]:
            raise ValueError("Uncompressed score mismatch")
        for arm in ("fixed", "fixed_capped"):
            label = "plain_tagged" if arm == "fixed" else "plain_capped_tagged"
            path = out/f"{key}.{fmt}_{label}.mp4"
            args = arguments(arm, path)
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
    for fmt in ("hdr10", "hlg"):
        run(args.root, key, fmt, masks)
