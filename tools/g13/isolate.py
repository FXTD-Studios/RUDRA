"""G03 controlled YUV replay. Supply the sequence_probe executable and paired_delivery fixtures."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import time

import numpy as np

from tools.g13.paired_delivery import TRANSFERS, chart, compare, d, decode, patches, probe, stable_neighbours, subset

FIT = ("artist_workshop", "hangar_interior")
CONFIRM = ("basement_boxing_ring", "empty_workshop", "fade")


def options(args, arm):
    cmd = list(args)
    i = cmd.index("-crf")
    if arm == "crf6":
        cmd[i+1] = "6"
    elif arm in ("lossless", "qp4"):
        del cmd[i:i+2]
        cmd[cmd.index("-x265-params")+1] += (":lossless=1" if arm == "lossless" else
                                             ":qp=4:psy-rd=0:psy-rdoq=0")
    elif arm != "shipped":
        raise ValueError(arm)
    return cmd


def raw(movie):
    return d.ff(["-i", str(movie), "-map", "0:v:0", "-fps_mode", "passthrough",
                 "-pix_fmt", "yuv420p10le", "-f", "rawvideo", "-"], b"")


def errors(feed, output, shape):
    n, h, w = shape
    def planes(data):
        return np.frombuffer(data, "<u2").reshape(n, h*w*3//2)
    diff = planes(feed).astype(float)-planes(output)
    return [float(np.sqrt(np.mean(x*x))) for x in np.split(diff, [h*w, h*w*5//4], axis=1)]


def qualifies(row, base):
    if row["result"] != "PASS":
        return False
    if "patches" in row:
        return all(p["result"] == "PASS" for p in row["patches"])
    return (row["neighbourhood"]["result"] != "FAIL" and row["suppressed"] <= base["suppressed"]
            and row["residual_p95"] <= base["residual_p95"]
            and all(a <= b for a, b in zip(row["rmse"], base["rmse"], strict=True)))


def scene(exe, fixtures, source, out, name, arms, log):
    if name == "fade":
        rgb = chart()
    else:
        buf = probe(source/f"tif_{name}_4k_0-8_1.shipped.mkv", "gbrp16le", "pc")
        lut = d.pq_to_nits(np.arange(65536)/65535.)
        rgb = lut[np.frombuffer(buf, "<u2").reshape(9, 720, 1280, 3)]
    ref = rgb @ d.W
    mask = stable_neighbours(rgb, ref) if name != "fade" else None
    files = sorted((fixtures/name).glob("*.npy"))
    if len(files) != len(rgb) or any(not np.array_equal(np.load(p), x.astype("f4")) for p, x in zip(files, rgb)):
        raise ValueError("Fixture mismatch")
    prior = {r["target"]: r for r in map(json.loads, (fixtures/"scores.jsonl").read_bytes().splitlines())
             if r["clip"] == name}
    for target in TRANSFERS:
        key = f"{name}_{target}"
        original = fixtures/f"{key}.mp4"
        if hashlib.sha256(original.read_bytes()).hexdigest() != prior[target]["digest"]:
            raise ValueError("Baseline digest mismatch")
        packed = out/f"{key}.rgb"
        args = subprocess.check_output([str(exe), str(fixtures/name), target, str(packed)],
                                       text=True, timeout=120).splitlines()[1:-1]
        split = args.index("-c:v")
        graph = "[0:v]"+args[split-1]+",format=yuv420p10le,split=2[v][raw]"
        direct = out/f"{key}_direct.mp4"
        feed = d.ff(args[:args.index("-vf")]+["-filter_complex", graph, "-map", "[v]"] +
                    args[split:]+[str(direct), "-map", "[raw]", "-c:v", "rawvideo", "-f", "rawvideo", "-"],
                    packed.read_bytes())
        if raw(direct) != raw(original):
            raise ValueError("Direct RGB replay mismatch " + key)
        if len(feed) != ref.size*3:
            raise ValueError("Bad YUV length")
        properties = "setparams=range=limited:color_primaries=bt2020:color_trc="+TRANSFERS[target][0]+":colorspace=bt2020nc"
        replay = args[:args.index("-vf")] + ["-vf", properties] + args[split:]
        replay[replay.index("rgb48le")] = "yuv420p10le"
        base = None
        for arm in arms:
            movie = out/f"{key}_{arm}.mp4"
            cmd = options(replay, arm)
            start = time.perf_counter()
            d.ff(cmd+[str(movie)], feed)
            elapsed = time.perf_counter()-start
            output = raw(movie)
            if arm == "shipped" and output != raw(original):
                raise ValueError("Production replay mismatch " + key)
            if arm == "lossless" and output != feed:
                raise ValueError("Lossless mismatch " + key)
            y = decode(movie, target, ref.shape)
            if name == "fade":
                details = patches(ref, y)
                result = dict(patches=details, result="PASS" if all(p["result"] == "PASS" for p in details) else "FAIL")
            else:
                result = dict(**compare(ref, y), neighbourhood=subset(mask, y))
                if arm == "shipped" and any(prior[target][k] != v for k, v in result.items()):
                    raise ValueError("Prior scores changed")
            row = dict(clip=name, target=target, arm=arm, seconds=elapsed, bytes=movie.stat().st_size,
                       rmse=errors(feed, output, ref.shape), feed=hashlib.sha256(feed).hexdigest(),
                       decoded=hashlib.sha256(output).hexdigest(), **result)
            if arm == "shipped":
                base = row
            row["qualifies"] = qualifies(row, base)
            log.write(json.dumps(row)+"\n")
            log.flush()
            print(key, arm, row.get("p95"), row["qualifies"], flush=True)
            yield row


def run(exe, fixtures, source, out):
    out.mkdir()
    with (out/"scores.jsonl").open("x") as log:
        fit = [r for name in FIT for r in scene(exe, fixtures, source, out, name,
                                                ("shipped", "lossless", "crf6", "qp4"), log)]
        cost = {}
        for arm in ("crf6", "qp4"):
            rows = [r for r in fit if r["arm"] == arm]
            if len(rows) == 4 and all(r["qualifies"] for r in rows):
                cost[arm] = sum(r["bytes"] for r in rows)
        chosen = min(cost, key=cost.get) if cost else "lossless"
        print("Confirmation arm", chosen, flush=True)
        for name in CONFIRM:
            list(scene(exe, fixtures, source, out, name, ("shipped", chosen), log))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for arg in ("exe", "fixtures", "source", "out"):
        parser.add_argument(arg, type=Path)
    run(**vars(parser.parse_args()))
