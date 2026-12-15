"""First dev-only selector. Each test fold consists of an entire unseen development title."""
import argparse
import json
from pathlib import Path

import numpy as np

from tools.h0.dev_screen import ROOT, digest, dump
from step16_source_curve import frame_features

REG = ROOT / "configs/experiments/h1_picker_dev_1_5.json"
KEYS = ("p10", "med", "p90", "top230", "top250", "pile255", "flat255", "sat_mid", "sat_nw")


def choose(x, train, losses, shot_ids):
    """Indices only within the training fold. The first choice is always the fallback."""
    std = train.std(axis=0)
    dist = np.linalg.norm((train - x) / np.where(std > 0, std, 1), axis=1)
    nearest = {}
    for k in np.argsort(dist, kind="stable"):
        nearest.setdefault(shot_ids[k], k)
        if len(nearest) == 9:
            break
    if len(nearest) < 9 or dist.min() > 3:
        return 0
    sample = losses[list(nearest.values())]
    i = int(sample.mean(axis=0).argmin())
    gain = sample[:, 0] - sample[:, i]
    return i if (gain > 0).sum() >= 7 and gain.mean() >= .10 else 0


def run(root):
    reg = json.loads(REG.read_text())
    if digest(root / "measurements.json") != reg["measurements_sha256"]:
        raise ValueError("Expected registered development scores")
    records = json.loads((root / "measurements.json").read_text())
    titles = [r["asset"].split("_")[1] for r in json.loads((root / "inputs.json").read_text())["inputs"]]
    if len(titles) != 24 or len(set(titles)) != 3:
        raise ValueError("Expected 24 shots in three dev titles")
    keys = list(records)
    ids = np.array([int(k.split("_")[0]) for k in keys])
    title = np.array(titles)[ids]
    features, losses = [], []
    curves = reg["choices"]
    for k in keys:
        f = frame_features(np.load(root / k / "canonical.npy").astype(np.float32) / 255)
        features.append([f[j] for j in KEYS])
        results = records[k]["results"]
        losses.append([results[c]["primary"]["mae_median"] if results[c]["primary"]["pixels"] >= 50
                       else np.nan for c in curves])
    x, y = np.array(features), np.array(losses)
    eligible = np.isfinite(y).all(axis=1)
    selections = []
    for i in range(len(keys)):
        train = (title != title[i]) & eligible
        selections.append(choose(x[i], x[train], y[train], ids[train]))
    picks = np.array(selections)
    switched = eligible & (picks != 0)
    err = y[eligible]
    gain = (err[:, 0] - err[np.arange(len(err)), picks[eligible]]).sum()
    room = (err[:, 0] - err.min(axis=1)).sum()
    coverage = float(switched.sum()/eligible.sum()) if eligible.any() else 0.
    capture = float(gain/room) if room > 0 else 0.
    real, colour, losses_db = [], [], []
    for i, k in enumerate(keys):
        rows = records[k]["results"]
        a, b = rows[curves[0]], rows[curves[picks[i]]]
        pu = [b["raw_pu"][ev]["db"] - a["raw_pu"][ev]["db"] for ev in ("-3", "0", "3")]
        if switched[i]:
            losses_db.append(pu[1])
        if k.endswith("_real_trim"):
            real.append(pu)
            va, vb = (r["median_colour_only_de_itp"] for r in (a, b))
            if va is not None and vb is not None:
                colour.append(vb - va)
    harm = float(np.mean(np.array(losses_db) < -1)) if losses_db else None
    rgb = np.mean(real, axis=0)
    checks = {"coverage": coverage >= .5, "capture": capture >= .6, "loss": harm is not None and harm < .02,
              "real_pu": len(real) == 24 and bool((rgb >= 0).all()),
              "real_colour": bool(colour) and float(np.mean(colour)) <= 0}
    return {"registration": digest(REG), "eligible": int(eligible.sum()), "switched": len(losses_db),
            "coverage": coverage, "capture": capture, "loss_fraction": harm, "real_pu_db_change": rgb.tolist(),
            "paired_real_colour": len(colour), "colour_delta": float(np.mean(colour)) if colour else None,
            "checks": checks, "verdict": "PASS" if all(checks.values()) else "FAIL",
            "decisions": {k: curves[j] for k, j in zip(keys, selections)}}


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("root", type=Path)
    p.add_argument("out", type=Path)
    a = p.parse_args()
    dump(a.out, run(a.root))
