"""G02 amendment 9. Fixed-pair comparison of archived RC1 development variants."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import cv2
import numpy as np

from shadow_pair import decoded, dev, W2020

VARIANTS = ("shipped", "no_clean", "no_static")


def classify(values, ref):
    valid = values.min(1) > 0
    change = np.zeros(len(values))
    change[valid] = np.log2(values[valid, 1]/values[valid, 0])
    residual = np.abs(change-ref)
    opposite = valid & (change*ref < 0) & (np.abs(change) > .10)
    return opposite, dict(opposite=int(opposite.sum()), zeros=int((~valid).sum()),
                          quiet=int((valid & (np.abs(change) <= .10)).sum()),
                          follows=int((valid & (change*ref > 0) & (np.abs(change) > .10)).sum()),
                          agrees=int((valid & (residual <= .10)).sum()),
                          median_error=float(np.median(residual[valid])) if valid.any() else None)


def inspect(base, root, out, prev, scores):
    name = prev["clip"]
    pairs = np.genfromtxt(root/"g02-pair"/(name+".csv"), names=True, delimiter=",")
    t, r, c = [pairs[k].astype(int) for k in ("frame","row","column")]
    # At 1280x720 -> 960x540 each area sample overlaps exactly two rows and columns.
    rr = (4*r//3)[:, None] + [0, 0, 1, 1]
    cc = (4*c//3)[:, None] + [0, 1, 0, 1]
    src = decoded(base/f"{name}.24.sdr.mkv", (48,720,1280,3))
    same = (src[t[:, None], rr, cc] == src[t[:, None]-1, rr, cc]).all((1,2))
    del src
    if same.sum() != prev["sdr420"]["rgb_unchanged"]:
        raise ValueError("Footprint mismatch")
    result = dict(clip=name, selected=int(same.sum()))
    if not same.any():
        return result
    pairs = pairs[same]
    t, r, c = t[same], r[same], c[same]
    ref = np.log2(pairs["ref_new"]/pairs["ref_old"])
    lut = dev.b0.pq_to_nits(np.arange(65536)/65535.).astype(np.float32)
    flags, columns = [], [t, r, c, ref]
    header = ["frame","row","column","reference_step"]
    for variant in VARIANTS:
        raw = dev.decode_codes(base/f"{name}.24.{variant}.master.mkv", 1280, 720)
        values = np.full((len(t), 2), np.nan)
        for i, frame in enumerate(raw):
            area = cv2.resize(lut[frame] @ W2020, (960,540), interpolation=cv2.INTER_AREA)
            for j in (0,1):
                sel = t == i+1-j
                values[sel,j] = area[r[sel], c[sel]]
        del raw
        if i != 47 or not np.isfinite(values).all():
            raise ValueError("Frame mismatch")
        if variant == "shipped":
            baseline = values
            np.testing.assert_allclose(values, np.column_stack([pairs["hdr420_old"], pairs["hdr420_new"]]),
                                       rtol=1e-6, atol=0)
        opp, stats = classify(values, ref)
        flags.append(opp)
        stats["identical"] = int((values == baseline).all(1).sum())
        stats["exact_flat"] = int((values[:, 0] == values[:, 1]).sum())
        both_black = values.max(1) == 0
        stats["both_black"] = int(both_black.sum())
        stats["black_from_black_input"] = int((both_black & (pairs["sdr420_old"] == 0)
                                               & (pairs["sdr420_new"] == 0)).sum())
        score = scores[name,variant]
        stats["clip_motion_p95"] = score["shadow_motion_p95"]
        stats["clip_level_mae"] = score["shadow_level_mae"]
        stats["clip_p95"] = score["p95"]["shadows"]
        result[variant] = stats
        columns.extend(values.T)
        header.extend([variant+"_old", variant+"_new"])
    if not flags[0].all():
        raise ValueError("Baseline selection drift")
    result["persistent"] = int((flags[1] & flags[2]).sum())
    np.savetxt(out/(name+".csv"), np.column_stack(columns), delimiter=",", comments="",
               header=",".join(header), fmt="%.15g")
    print(result, flush=True)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--base", type=Path, default=Path("G:/datasets/g02_dev48_1_5"))
    args = parser.parse_args()
    cv2.setNumThreads(1)
    out = args.root/"g02-stages"
    out.mkdir(exist_ok=True, parents=True)
    prev = json.loads((args.root/"g02-pair/summary.json").read_text())
    scores = {(d["clip"], d["variant"]): d for d in map(json.loads,
              (args.base/"g02_dev48_scores.jsonl").read_text().splitlines()) if d["fps"] == 24}
    with ThreadPoolExecutor(max_workers=2) as pool:
        rows = list(pool.map(lambda p: inspect(args.base, args.root, out, p, scores), prev))
    if sum(row["selected"] for row in rows) != 497:
        raise ValueError("Selection mismatch")
    (out/"summary.json").write_text(json.dumps(rows, indent=2, allow_nan=False))
