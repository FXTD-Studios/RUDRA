#!/usr/bin/env python3
"""1.5 Step 8: check each SDR path against a frame the real tool rendered, before it may be drawn.

    python pipeline/check_sdr_paths.py configs/sdr_path_refs.json --report reports/sdr_paths_check_1_5.md

The references file lists, per path, scene-linear EXRs and the SDR the real tool made from each (Resolve or the
vendor's own tool with the vendor LUT, OCIO's ociodisplay for ACES), the exposure it was made at and the input
primaries:

    {"refs": [{"path": "lut:arri_k1s1_logc3", "exr": "G:/refs/chart.exr", "sdr": "G:/refs/chart_k1s1.png",
               "ev": 0.0, "primaries": "rec709"}], "tolerance_codes": 2.0}

The path renders the EXR with no grade and no damage; it passes when the 99th percentile of the absolute code
difference (8-bit) is within the tolerance. Paths with no reference are listed as unchecked, and
`pipeline/sdr_paths.py` should not draw them for a corpus that claims the path (the report says which).
Built-in checks (no reference needed): BT.2390 maps the master's peak to the display's and leaves the mid-tones;
each log encoding puts 18 % grey at its published code.
"""
from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from pipeline import sdr_paths  # noqa: E402

# 18 % grey in each encoding, as published (ARRI LogC3 EI 800, ARRI LogC4, RED Log3G10 v3, Sony S-Log3).
GREY_CODES = {"logc3": 0.3910, "logc4": 0.2784, "log3g10": 0.3333, "slog3": 420.0 / 1023.0}


def builtin_checks() -> list[tuple[str, bool, str]]:
    out = []
    for name, want in GREY_CODES.items():
        got = float(sdr_paths.LOG_ENCODINGS[name](np.array([0.18]))[0])
        out.append((f"{name}: 18 % grey", abs(got - want) < 0.002, f"{got:.4f} (published {want:.4f})"))
    for peak in (1000.0, 4000.0):
        top = float(sdr_paths.bt2390_eetf(np.array([peak]), peak)[0])
        mid = float(sdr_paths.bt2390_eetf(np.array([10.0]), peak)[0])
        out.append((f"bt2390 {peak:.0f}: peak -> 100 nits", abs(top - 100.0) < 0.5, f"{top:.2f} nits"))
        out.append((f"bt2390 {peak:.0f}: 10 nits kept", abs(mid - 10.0) < 0.5, f"{mid:.2f} nits"))
    return out


def read_image(path: str) -> np.ndarray:
    os.environ.setdefault("OPENCV_IO_ENABLE_OPENEXR", "1")
    import cv2
    img = cv2.imread(path, cv2.IMREAD_UNCHANGED | cv2.IMREAD_ANYDEPTH | cv2.IMREAD_ANYCOLOR)
    if img is None:
        raise FileNotFoundError(path)
    return img[..., :3][..., ::-1]


def check_ref(ref: dict, luts: dict, tol: float) -> tuple[str, bool, str]:
    path = ref["path"]
    if path.startswith("lut:") and path[4:] not in luts:
        return (path, False, "its LUT is not in configs/sdr_luts.json (or the file is missing)")
    if path in sdr_paths.OCIO_PATHS and not sdr_paths.ocio_available(path):
        return (path, False, "OpenColorIO with this built-in config is not installed here")
    lin = read_image(ref["exr"]).astype(np.float32)
    want = read_image(ref["sdr"])
    want = want.astype(np.float32) / (65535.0 if want.dtype == np.uint16 else 255.0)
    recipe = sdr_paths.draw_render(np.random.default_rng(0), luts=luts, paths=[path], grade_probability=0.0,
                                   codec_probability=0.0)
    recipe["render_ev"], recipe["damage"] = float(ref.get("ev", 0.0)), {}
    recipe["params"].update(ref.get("params", {}))
    if ref.get("oetf"):   # the reference tool's own output encoding (PR #109 review), else the path's default
        recipe["oetf"] = ref["oetf"]
    got = sdr_paths.render_codes(lin, recipe, 0.0, ref.get("primaries", "rec709"))
    if got.shape != want.shape:
        return (path, False, f"size {got.shape[:2]} against the reference's {want.shape[:2]}")
    d = np.abs(got - want) * 255.0
    p99, mean = float(np.percentile(d, 99)), float(d.mean())
    return (f"{path} ({Path(ref['sdr']).name})", p99 <= tol, f"p99 {p99:.2f} codes, mean {mean:.2f} (limit {tol})")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("refs", nargs="?", help="the references JSON (optional: built-in checks only without it)")
    ap.add_argument("--luts", default=None, help="the LUT config (default configs/sdr_luts.json)")
    ap.add_argument("--report", default=None)
    a = ap.parse_args(argv)
    luts = sdr_paths.load_lut_config(a.luts)
    rows = [("built-in", *r) for r in builtin_checks()]
    checked = set()
    if a.refs:
        cfg = json.loads(Path(a.refs).read_text(encoding="utf-8"))
        tol = float(cfg.get("tolerance_codes", 2.0))
        for ref in cfg.get("refs", []):
            name, ok, why = check_ref(ref, luts, tol)
            rows.append(("reference", name, ok, why))
            if ok:
                checked.add(ref["path"])
    avail = sdr_paths.available_paths(luts)
    unchecked = [p for p in avail if p not in checked and p not in sdr_paths.CURVE_PATHS and p != "bt2390"]
    lines = ["# SDR paths check (1.5 Step 8)", "", "| kind | check | result | detail |", "|---|---|---|---|"]
    lines += [f"| {k} | {n} | {'pass' if ok else 'FAIL'} | {d} |" for k, n, ok, d in rows]
    lines += ["", "Available here: " + ", ".join(avail), "",
              "Checked against a real render: " + (", ".join(sorted(checked)) or "none"),
              "Not checked yet (do not draw for a corpus that claims them): " + (", ".join(unchecked) or "none"),
              "Missing: " + "; ".join(f"{k} ({v})" for k, v in sdr_paths.MISSING_PATHS.items())]
    text = "\n".join(lines) + "\n"
    print(text)
    if a.report:
        Path(a.report).parent.mkdir(parents=True, exist_ok=True)
        Path(a.report).write_text(text, encoding="utf-8")
    return 0 if all(ok for _, _, ok, _ in rows) else 1


if __name__ == "__main__":
    raise SystemExit(main())
