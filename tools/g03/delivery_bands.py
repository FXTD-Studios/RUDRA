"""Measure the location and motion cost of G03 delivery errors."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from preencode import g

EDGES = [.05, .1, .25, .5, 1., 2., 5., 10.]


def measure(master, output, fmt, *, key="m480_hd"):
    if key not in {f"m{int(t):03d}_{size}" for t in g.STARTS for size in g.SIZES}:
        raise ValueError("Expected a registered excerpt")
    info = g.probe(output)
    g.validate_delivery(info, key, fmt)
    w,h = info["width"],info["height"]
    return score_frames(master,output,fmt,w,h)


def score_frames(master,output,fmt,w,h):
    vf = "scale=in_color_matrix=bt2020:in_range=tv:out_range=full"
    still_hist = np.zeros(4000, np.int64)
    motion_hist = np.zeros(4000, np.int64)
    bins = np.zeros((len(EDGES)-1, 4), np.int64)
    frame_stats = []
    before = None
    kind = "hlg" if fmt == "hlg" else "pq"
    for i, (mc, dc) in enumerate(zip(g.frames(master,w,h),
                                     g.frames(output,w,h,vf), strict=True)):
        light = g.to_nits(mc,"pq")
        eligible = (light >= g.LOW) & (light <= g.HIGH)
        if before is not None:
            prev, prev_codes, was_eligible = before
            keep = eligible & was_eligible
            new = light[keep]
            ref = np.log2(new)-np.log2(prev[keep])
            still = np.abs(ref) <= g.STILL
            motion = np.abs(ref) > g.LIMIT
            def log(frame):
                return np.log2(np.maximum(g.to_nits(frame[keep],kind),g.FLOOR))
            delta = log(dc)-log(prev_codes)
            err = np.abs(delta)
            bad = still & (err > g.LIMIT)
            suppressed = motion & (err <= g.LIMIT)
            for j, mask in enumerate((still, bad, motion, suppressed)):
                bins[:, j] += np.histogram(new[mask], bins=EDGES)[0]
            frame_stats.append([i, int(still.sum()), int(bad.sum())])
            for hist, changes in [(still_hist,err[still]),(motion_hist,abs(delta[motion]-ref[motion]))]:
                hist += np.histogram(np.minimum(changes,4-1e-6),bins=4000,range=(0,4))[0]
        before = light, dc, eligible
    if len(frame_stats) != 299:
        raise ValueError("Missing frames")
    def quantile(hist):
        if hist.sum() < g.SUPPORT:
            return None
        return round((int(np.searchsorted(hist.cumsum(),.95*hist.sum()))+1)*.001,3)
    totals = bins.sum(0)
    if totals[0] != still_hist.sum() or totals[2] != motion_hist.sum():
        raise ValueError("Band totals changed")
    return dict(p95=quantile(still_hist), motion_error_p95=quantile(motion_hist),
                totals=totals.tolist(), bins=bins.tolist(), frames=frame_stats)


def run(root, fmt):
    key = "m480_hd"
    for variant in ("native","plain_tagged","uniform","exact"):
        path = (root/f"{key}.{fmt}.mp4" if variant=="native"
                else root/"proxy"/f"{key}.{fmt}_{variant}.mp4")
        old = json.loads((path.with_suffix(".score.json") if variant=="native"
                          else path.with_suffix(".json")).read_text())
        stats = measure(root/f"{key}.master.mkv",path,fmt)
        if stats["p95"] != old["p95"] or stats["totals"][0] != old["pairs"]:
            raise ValueError("Baseline mismatch")
        report = dict(fmt=fmt, variant=variant, edges=EDGES, columns=["still","over","motion","suppressed"],
                      frame_columns=["frame","still","over"], **stats)
        (root/f"{key}.{fmt}_{variant}.bands.json").write_text(json.dumps(report,indent=2))
        print(fmt, variant, stats["totals"], stats["p95"], stats["motion_error_p95"],flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    args = parser.parse_args()
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(lambda fmt: run(args.root,fmt), ("hdr10","hlg")))
