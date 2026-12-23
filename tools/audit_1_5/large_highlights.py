"""Compare the optional 0.5 EV large-region cap against default analytic EXRs."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import cv2
import numpy as np
import OpenEXR

from highlight_quality import sd, Y2020, edge_score, analytic_y


def groups(root):
    initial = json.loads((root / "pairs.json").read_text())
    shots = {row["shot"] for row in initial}
    items = json.loads(Path("configs/compare_set_step10.json").read_text())["items"]
    yield "original", initial
    extra = []
    for item in items:
        if item["kind"] != "meridian" or item["shot"] in shots:
            continue
        codes = cv2.imread(item["sdr_path"])
        white = (codes.min(2) >= 254).astype("uint8")
        if white.mean() < 0.005:
            continue
        area = cv2.connectedComponentsWithStats(white)[2][1:, 4]
        if area.max() >= 0.005 * white.size:
            extra.append(item)
    yield "additional", extra


def render(cli, item, path, params):
    subprocess.run([cli, "master", "analytic", item["sdr_path"], "--out", path,
                    "--params", json.dumps(params)], check=True, stdout=subprocess.DEVNULL)
    meta = json.loads(path.with_suffix(".json").read_text())
    if params and "large dome limit 0.5 EV" not in meta["clip_fill"]:
        raise ValueError("The CLI did not apply the cap")
    with OpenEXR.File(str(path)) as f:
        rgb = f.channels()["RGB"].pixels.copy()
    return rgb, analytic_y(path)


def compare(cli, root, item, folder, original):
    name = item["asset_id"][:7]
    default, y0 = render(cli, item, folder / "default.exr", {})
    limited, y1 = render(cli, item, folder / "limited.exr", {"clip_fill_large_max_ev": 0.5})
    if original:
        with OpenEXR.File(str(root / (name + ".exr"))) as f:
            np.testing.assert_array_equal(default, f.channels()["RGB"].pixels)
    codes, rgb = sd.read_frame(item["sdr_path"], item["hdr_path"], "2020", 1280)
    ref = rgb @ Y2020
    white = codes.min(2) >= 254 / 255
    _, labels, stats, _ = cv2.connectedComponentsWithStats(white.astype("uint8"))
    large = white & (stats[labels, 4] >= 0.005 * white.size)
    changed = np.any(default != limited, axis=2)
    row = dict(asset=name, shot=item["shot"], curve=item["sdr_curve"], changed=int(changed.sum()),
               outside=int((changed & ~large).sum()), large_pixels=int(large.sum()))
    for key, y in (("default", y0), ("limited", y1)):
        row[key] = edge_score(y, ref, white)
    return row


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("root", type=Path)
    args = parser.parse_args()
    results = {}
    with tempfile.TemporaryDirectory() as tmp:
        for group, items in groups(args.root):
            rows = []
            for item in items:
                r = compare(args.cli, args.root, item, Path(tmp), group == "original")
                print(group, r["asset"], r["changed"], r["outside"],
                      *[(r[k]["false_edges"], r[k]["retained"], round(r[k]["error_sum"], 2))
                        for k in ("default", "limited")], flush=True)
                rows.append(r)
            results[group] = rows
    (args.root / "large-cap.json").write_text(json.dumps(results, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
