"""G03 video native opt-in equivalence checks. Use only with registered dev captures."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

from tools.g13.isolate import raw
from tools.g13.paired_delivery import TRANSFERS, decode
from tools.g13.video_capture import REG, video_args
from tools.g13.video_isolate import SHAPE


def select(rows):
    groups = {(r["key"], r["arm"]): r for r in rows}
    clips = json.loads(REG.read_bytes())["data"]
    keys = [f"{clip}_{target}" for clip in clips for target in TRANSFERS]
    expected = {(k, a) for k in keys for a in ("shipped", "lossless", "qp4", "qp1")}
    if set(groups) != expected or len(rows) != len(expected):
        raise ValueError("Incomplete study")
    costs = {}
    for arm in ("qp4", "qp1"):
        if all(groups[k, arm]["qualifies"] for k in keys):
            costs[arm] = sum(groups[k, arm]["bytes"] for k in keys)
    if not costs:
        raise ValueError("No qualifying candidate")
    return min(costs, key=costs.get), groups


def run(cli, source, capture, scores, out):
    selected, groups = select([json.loads(x) for x in scores.read_bytes().splitlines()])
    out.mkdir()
    with (out/"verified.jsonl").open("x") as log:
        for name in json.loads(REG.read_bytes())["data"]:
            src = source/f"tif_{name}_4k_0-8_1.sdr.mkv"
            for target in TRANSFERS:
                key = name+"_"+target
                old = json.loads((capture/f"{key}.mp4.json").read_bytes())
                for arm in ([selected, "shipped"] if name == "artist_workshop" else [selected]):
                    dst = out/f"{key}_{arm}.mp4"
                    cmd = video_args(cli, src, dst, target, out)
                    if arm != "shipped":
                        cmd.extend(["--hevc-quality", arm])
                    subprocess.run(cmd, check=True, timeout=240)
                    meta = json.loads(Path(str(dst)+".json").read_bytes())
                    if any(meta[k] != old[k] for k in ("max_cll", "max_fall", "timing", "input_contract",
                                                       "delivery_format", "clean_skies", "frames")):
                        raise ValueError("Changed master "+key)
                    decoded = hashlib.sha256(raw(dst)).hexdigest()
                    if (not meta["qc"]["passed"] or decoded != groups[key, arm]["decoded"] or
                            meta.get("hevc_quality", "shipped") != arm):
                        raise ValueError("Video mismatch "+key)
                    decode(dst, target, SHAPE)
                    log.write(json.dumps(dict(key=key, arm=arm, decoded=decoded, bytes=dst.stat().st_size,
                                              elapsed=meta["elapsed_seconds"]))+"\n")
                    log.flush()
                    print(key, arm, "verified", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for arg in ("cli", "source", "capture", "scores", "out"):
        parser.add_argument(arg, type=Path)
    run(**vars(parser.parse_args()))
