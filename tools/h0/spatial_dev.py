"""H4 spatial smoothing experiment. Development only at the registered resolution."""
import argparse
import json
from pathlib import Path

import cv2
import numpy as np

from tools.h0.ictcp_dev import ROOT, digest, dump, run, smooth

REG = ROOT / "configs/experiments/h4_spatial_dev_1_5.json"


def spatial(stops):
    out = np.zeros_like(stops)
    for mask in (stops > 0, stops < 0):
        if not mask.any():
            continue
        weights = cv2.GaussianBlur(mask.astype(float), (13, 13), 2.)
        field = cv2.GaussianBlur(np.where(mask, stops, 0.), (13, 13), 2.)
        distance = cv2.distanceTransform(mask.astype(np.uint8), cv2.DIST_L2, cv2.DIST_MASK_PRECISE)
        out[mask] = (field[mask] / weights[mask]) * smooth(distance[mask].astype(float) / 6)
    return np.clip(out, -2., 2.)


def screen(root, family, previous):
    if digest(previous) != json.loads(REG.read_text())["h3_sha256"]:
        raise ValueError("Unexpected H3 comparison")
    h3 = json.loads(previous.read_text())
    report = run(root, family, registration=REG, filter_stops=spatial)
    apply_safety_checks(report)
    report["contrast_change_vs_h3"] = report["real_contrast"] - h3["real_contrast"]
    return report


def apply_safety_checks(report):
    report["checks"].update(no_large_loss=not report["losses"],
                            spread_coverage=report["spread"] == 61417 and 2*report["spread_changed"] >= 61417)
    report["verdict"] = "PASS" if all(report["checks"].values()) else "FAIL"


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for key in ("root", "family", "previous", "out"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    dump(args.out, screen(args.root, args.family, args.previous))
