"""1.5 Step 6: rudra.genfill.settle.AlphaSettle applied to a finished fill folder, for the gates (Windows .venv, OpenEXR).

    python tools/settle_fill.py --frames <PNG stills> --master <EXRs> --fill <EXRs> --out <new fill folder> [--beta 0.25]

Writes the settled frames beside nothing else: <out>/<frame>.exr and a copy of genfill.json with stats.settle_alpha.
The fill folder itself is not touched. Then: python tmp/09V_test/v4_gates/shot_gates.py --frames .. --master .. --fill <out>
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

import cv2
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from rudra.genfill.run import GENERATED, GENERATED_PARTS, read_frame, write_frame  # noqa: E402
from rudra.genfill.settle import SETTLE_BETA, AlphaSettle  # noqa: E402


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--frames", required=True)
    ap.add_argument("--master", required=True)
    ap.add_argument("--fill", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--beta", type=float, default=SETTLE_BETA)
    ap.add_argument("--no-view", action="store_true",
                    help="settle without the R re-check (the 29 Nov study's behaviour); default: the ACES 2.0 SDR view, "
                         "as rudra/genfill/run.py uses since the PR #109 review")
    a = ap.parse_args(argv)
    pngs = sorted(Path(a.frames).glob("*.png"))
    ms = sorted(Path(a.master).glob("*.exr"))
    fs = sorted(Path(a.fill).glob("*.exr"))
    # PR #109 review: frames are paired by number, never by list position, and every fill frame needs its source
    # and master; the output is a new folder (never the master's or the fill's).
    def num(p):   # the frame number: the last run of digits in the name
        d = re.findall(r"\d+", p.stem)
        return int(d[-1]) if d else None
    by_png, by_m = {num(p): p for p in pngs}, {num(p): p for p in ms}
    missing = [f.name for f in fs if num(f) not in by_png or num(f) not in by_m]
    if missing or not fs:
        sys.exit(f"no matching source PNG / master EXR for: {', '.join(missing[:5]) or 'any fill frame'}")
    out = Path(a.out)
    if out.resolve() in (Path(a.fill).resolve(), Path(a.master).resolve(), Path(a.frames).resolve()):
        sys.exit("--out must be a new folder, not the fill, master or frames folder")
    if out.exists() and any(out.iterdir()):
        sys.exit(f"--out {out} already holds files: give a new folder")
    out.mkdir(parents=True, exist_ok=True)
    view = None
    gj0 = Path(a.fill) / "genfill.json"
    rerender = gj0.exists() and bool(json.loads(gj0.read_text(encoding="utf-8")).get("rerender"))
    if not a.no_view and not rerender:
        from rudra.aces_view import ACES2View
        view = ACES2View(threads=8)
    print(f"R re-check: {'on (ACES 2.0 SDR view)' if view is not None else 'off'}", flush=True)
    s = AlphaSettle(a.beta)
    n = len(fs)
    for i in range(n):
        im = cv2.imread(str(by_png[num(fs[i])]), cv2.IMREAD_UNCHANGED)[..., :3][..., ::-1]
        codes = np.rint(im.astype(np.float32) / (257.0 if im.dtype == np.uint16 else 1.0)).astype(np.uint8)
        master = read_frame(by_m[num(fs[i])])
        fill = read_frame(fs[i])
        alpha = np.asarray(fill["channels"].get(GENERATED, np.zeros(codes.shape[:2], np.float32)), np.float32)
        hi = fill["channels"].get(GENERATED_PARTS[0])
        new_ap1, new_alpha = s.apply(codes, master["ap1"], fill["ap1"], alpha, view=view)
        write_frame(out / fs[i].name, fill, new_ap1, new_alpha, {}, highlight=None if hi is None else np.asarray(hi) > 0)
        print(f"{i + 1}/{n} {fs[i].name}", flush=True)
    gj = Path(a.fill) / "genfill.json"
    if gj.exists():
        g = json.loads(gj.read_text(encoding="utf-8"))
        g.setdefault("stats", {}).update({"settle_alpha": a.beta, "settled_pixels": s.settled_pixels, "settled_after": str(a.fill)})
        (out / "genfill.json").write_text(json.dumps(g, indent=1), encoding="utf-8")
    print(f"settled pixels: {s.settled_pixels}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
