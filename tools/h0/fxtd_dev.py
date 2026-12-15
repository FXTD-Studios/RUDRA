"""H8 paired menu transfer check on FXTD pipeline validation material only."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
from collections import defaultdict

import cv2
import numpy as np

from tools.h0 import dev_screen as screen
from tools.h0.metrics import picture

REG = screen.ROOT/"configs/experiments/h8_fxtd_1_5.json"


def select(rows):
    scenes = defaultdict(list)
    excluded = set()
    for r in rows:
        if r["split"] != "val":
            excluded.add(r["scene_id"])
        else:
            scenes[r["scene_id"]].append(r)
    if set(scenes) & excluded:
        raise ValueError("Scene overlap with another split")
    return [sorted(items, key=lambda r: r["frame_index"])[len(items)//2]
            for _, items in sorted(scenes.items())]


def summary(rows):
    use = [r for r in rows if r["bt1886_shoulder"]["primary"]["pixels"] >= 50]
    result = dict(n=len(rows), eligible=len(use))
    for arm in ("bt1886_shoulder", "agx", "aces"):
        def mean(values):
            return float(np.mean(values)) if values and None not in values else None
        result[arm] = dict(
            mae=mean([r[arm]["primary"]["mae_median"] for r in use]),
            pu=[mean([r[arm]["raw_pu"][ev]["db"] for r in rows]) for ev in ("-3", "0", "3")])
        for key in ("contrast_error_p95_stops", "median_itp_hue_degrees", "median_colour_only_de_itp"):
            result[arm][key] = mean([r[arm][key] for r in use])
    a, b = result["bt1886_shoulder"], result["agx"]
    if use:
        diff = np.array([r["bt1886_shoulder"]["primary"]["mae_median"]-r["agx"]["primary"]["mae_median"]
                         for r in use])
        samples = np.random.default_rng(20261215).choice(diff, size=(20000, len(diff))).mean(axis=1)
        result["interval"] = np.percentile(samples, [2.5, 97.5]).tolist()
    result["qualified"] = (len(use) >= 8 and b["mae"] <= .8*a["mae"] and result["interval"][0] > 0
                           and all(x is not None and y is not None and y >= x-.1 for x, y in zip(a["pu"], b["pu"]))
                           and all(None not in (a[k], b[k]) and b[k] <= a[k] for k in a if k not in ("pu", "mae")))
    return result


def run(out):
    cfg = json.loads(REG.read_bytes())
    manifest = Path(cfg["manifest"])
    if (screen.digest(manifest) != cfg["manifest_sha256"] or
            screen.digest(screen.b0.CLI) != cfg["cli_sha256"]):
        raise ValueError("Unregistered manifest or CLI")
    items = select(json.loads(line) for line in manifest.read_bytes().splitlines() if line)
    if len(items) != 16:
        raise ValueError("Missing scenes")
    out.mkdir()
    for curve in cfg["curves"]:
        screen.dump(out/(curve+".json"), {"analytic": True, "source_curve": curve})

    def process(pair):
        i, item = pair
        name = f"fxtd_{i:02}"
        folder = out/name
        folder.mkdir()
        codes, nits = screen.real.read(item)
        size = (320, 2*round(160*codes.shape[0]/codes.shape[1]))
        codes = screen.byte(cv2.resize(codes, size, interpolation=cv2.INTER_AREA))
        target = cv2.resize(nits, size, interpolation=cv2.INTER_AREA)[None]
        movie = folder/"canonical.mkv"
        screen.ffmpeg(["-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{size[0]}x{size[1]}", "-r", "24",
                       "-i", "-", "-vf", "scale=out_color_matrix=bt709:out_range=tv", "-c:v", "ffv1",
                       "-pix_fmt", "yuv420p", "-color_primaries", "bt709", "-color_trc", "bt709",
                       "-colorspace", "bt709", "-color_range", "tv", str(movie)], codes.tobytes())
        row = dict(asset=item["asset_id"], family=item["sdr_curve"], codec=item["sdr_codec"],
                   sdr=screen.digest(Path(item["sdr_path"])), hdr=screen.digest(Path(item["hdr_path"])),
                   source=screen.digest(movie))
        for curve in cfg["curves"]:
            screen.render(out, (name, "canonical", curve))
            if screen.digest(movie) != row["source"]:
                raise ValueError("Input changed")
            rgb = screen.decode(folder/f"canonical_{curve}.mkv", target.shape)
            row[curve] = picture(rgb, target, codes[None])
        print(name, row["family"], "complete", flush=True)
        return row

    with ThreadPoolExecutor(max_workers=3) as pool:
        rows = list(pool.map(process, enumerate(items)))
    groups = {k: summary([r for r in rows if r["family"] == k]) for k in sorted({r["family"] for r in rows})}
    groups["pooled_1000"] = summary([r for r in rows if r["family"].endswith("_1000")])
    screen.dump(out/"results.json", dict(registration=screen.digest(REG), groups=groups, scenes=rows))
    print(groups["pooled_1000"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out", type=Path)
    run(parser.parse_args().out.resolve())
