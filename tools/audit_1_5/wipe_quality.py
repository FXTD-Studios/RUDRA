"""Check RUDRA --view-check --wipe-check PNGs against the same frame shown alone."""
import json
import sys
from pathlib import Path

import cv2
import numpy as np

PAIRS = {
    "wipe100": ("sdr_graded", "model"),
    "wipe100_after203": ("sdr_graded", "model"),
    "wipe203": ("sdr_203", "model"),
    "wipe100_203": ("sdr_graded", "sdr_203"),
    "wipe100_203_quarter": ("sdr_graded", "sdr_203"),
    "wipe100_203_threequarters": ("sdr_graded", "sdr_203"),
    "wipe100_203_center": ("sdr_graded", "sdr_203"),
    "wipe100_return": ("sdr_graded", "model"),
    "wipe203_100": ("sdr_203", "sdr_graded"),
    "wipeCurve_100": ("sdr", "sdr_graded"),
    "wipe203_Curve": ("sdr_203", "sdr"),
}


def check(folder):
    def read(name):
        path = folder / f"view_{name}.png"
        image = cv2.imread(str(path), cv2.IMREAD_COLOR)
        if image is None:
            raise ValueError(f"Missing capture {path}")
        return image

    report = json.loads((folder / "report.json").read_text(encoding="utf-8"))
    if report["verdict"] != "GRABBED":
        raise ValueError("Viewer capture failed")
    # The viewer adds margins. Locate the picture from the standalone exposures,
    # independently of the wipe under test. Use a clip with detail at both edges.
    changed = np.any(read("sdr_graded") != read("sdr_203"), axis=(0, 2))
    columns = np.flatnonzero(changed)
    if not columns.size or abs(columns[0] + columns[-1] + 1 - changed.size) > 2:
        raise ValueError("Need a centered picture with distinct standalone readings at both edges")
    left, width = columns[0], columns[-1] + 1 - columns[0]
    failures = 0
    for label, pair in PAIRS.items():
        pos = {"wipe100_203_quarter": 0.25, "wipe100_203_threequarters": 0.75}.get(label, 0.5)
        if report[label]["wipe"] != pos:
            raise ValueError("Unexpected wipe position")
        image = read(label)
        mid = round(left + width * pos)
        # The wipe handle and its filtered edges are UI graphics.
        for name, columns in zip(pair, (slice(None, mid - 3), slice(mid + 3, None))):
            reference = read(name)
            if image.shape != reference.shape or min(mid, image.shape[1] - mid) <= 8:
                raise ValueError("Inconsistent capture dimensions")
            delta = cv2.absdiff(image[:, columns], reference[:, columns])
            count = np.count_nonzero(delta.any(axis=2))
            print(f"{label:18} {name:12} changed={count:6} max={delta.max():3} mean={delta.mean():.4f}")
            failures += count > 0
    return int(bool(failures))


if __name__ == "__main__":
    sys.exit(check(Path(sys.argv[1])))
