"""Step 6 of the 1.5 plan: the fill flicker the per-region fallback misses (04, analytic: T 0.226 stop, limit 0.10).

The flicker on 04 is steady pumping: the fill's level rises and falls over several frames on pixels the source holds
still, so the one-frame spike test (flickering_regions: a jump INTO and OUT OF a frame) never fires. This study
tries a settle pass after the fill: on pixels the source clips and holds still over a window of frames, the fill's
gain over the master (log2 of fill luminance / master luminance) is replaced by its median over that window, so the
fill keeps its level and detail but stops pumping. Only filled pixels change (rudra.generated > 0), so gate O holds.

  cache   pass 1: the shot's clipped pixels (source max code >= 245 on any frame) from the PNG stills;
          pass 2: per frame, on those pixels only: the source codes, the fill's and the master's luminance, and
          rudra.generated, from the uncompressed EXRs (tmp/09V_test/v4_gates/shot_gates.py read_exr). Resumable.
  measure gate T as shot_gates.py measures it (pixels the source clips, max code >= 250, and holds still within 2
          codes: p95 of the frame-to-frame |change| in stops), before and after the settle, for several windows

    python tools/settle_fill_study.py cache   --frames <PNGs> --master <EXRs> --fill <EXRs> --cache <dir>
    python tools/settle_fill_study.py measure --cache <dir> [--windows 2 3 4 6]
"""
from __future__ import annotations

import argparse
import json
import sys
import time
from pathlib import Path

import cv2
import numpy as np

# The 1.3 shot gates (tmp/09V_test/v4_gates/shot_gates.py) are a working copy outside git (PR #109 review): this
# study ran on 28 Nov 2026 (reports/settle_fill_04_analytic.md) and needs that copy to run again.
_GATES = Path(__file__).resolve().parents[1] / "tmp" / "09V_test" / "v4_gates"
sys.path.insert(0, str(_GATES))
try:
    from shot_gates import LUMA, read_exr  # noqa: E402
except ImportError:
    sys.exit(f"tools/settle_fill_study.py needs {_GATES / 'shot_gates.py'} (the 1.3 gate tools, not in git); "
             "rudra/genfill/settle.py and tools/settle_fill.py do not")


def codes(p: Path) -> np.ndarray:
    im = cv2.imread(str(p), cv2.IMREAD_UNCHANGED)[..., :3][..., ::-1]
    return im.astype(np.float32) / (65535.0 if im.dtype == np.uint16 else 255.0)


def cache(a) -> None:
    out = Path(a.cache)
    out.mkdir(parents=True, exist_ok=True)
    # Frames paired by number, never by list position; a fill frame without its source or master stops here
    # (PR #109 review).
    import re
    def num(p):
        d = re.findall(r"\d+", p.stem)
        return int(d[-1]) if d else None
    by_png = {num(p): p for p in Path(a.frames).glob("*.png")}
    by_m = {num(p): p for p in Path(a.master).glob("*.exr")}
    fs = sorted(Path(a.fill).glob("*.exr"), key=num)
    missing = [f.name for f in fs if num(f) not in by_png or num(f) not in by_m]
    if missing or not fs:
        sys.exit(f"no matching source PNG / master EXR for: {', '.join(missing[:5]) or 'any fill frame'}")
    pngs, ms = [by_png[num(f)] for f in fs], [by_m[num(f)] for f in fs]
    n = len(fs)
    t0 = time.monotonic()
    sel_p = out / "pixels.npy"
    if not (sel_p.exists() and (out / "meta.json").exists()):   # both, or the set is made again
        union = None
        for p in pngs[:n]:
            top = codes(p).max(-1) >= 245 / 255
            union = top if union is None else union | top
        np.save(sel_p, np.flatnonzero(union))
        (out / "meta.json").write_text(json.dumps({"frames": n, "shape": list(union.shape)}))
        print(f"pixels: {int(union.sum())} of {union.size}")
    sel = np.load(sel_p)
    done = 0
    for i in range(n):
        f = out / f"f{i:05d}.npz"
        if f.exists():
            continue
        if time.monotonic() - t0 > a.budget:
            break
        cd = codes(pngs[i]).reshape(-1, 3)[sel]
        fill, ex = read_exr(fs[i])
        master, _ = read_exr(ms[i])
        al = ex.get("rudra.generated")
        al = np.zeros(fill.shape[:2], np.float32) if al is None else al
        np.savez_compressed(f, cd=np.rint(cd * 255).astype(np.uint8),
                            yf=(fill.reshape(-1, 3)[sel] @ LUMA).astype(np.float32),
                            ym=(master.reshape(-1, 3)[sel] @ LUMA).astype(np.float32),
                            al=al.reshape(-1)[sel].astype(np.float16))
        done += 1
    left = sum(1 for i in range(n) if not (out / f"f{i:05d}.npz").exists())
    print(f"cached {done}; left {left}")


def gate_t(cd: np.ndarray, y: np.ndarray) -> tuple[float, float, int]:
    """shot_gates.py T over the cached pixels: frames x pixels."""
    st = []
    for i in range(1, len(y)):
        static = (cd[i].max(-1) >= 250) & (np.abs(cd[i].astype(np.int16) - cd[i - 1].astype(np.int16)).max(-1) <= 2) \
                 & (y[i] > 0) & (y[i - 1] > 0)
        if static.any():
            st.append(np.abs(np.log2(y[i][static]) - np.log2(y[i - 1][static])))
    s = np.concatenate(st) if st else np.zeros(0)
    return (float(np.median(s)), float(np.percentile(s, 95)), int(s.size)) if s.size else (float("nan"),) * 2 + (0,)


def settle(cd: np.ndarray, yf: np.ndarray, ym: np.ndarray, al: np.ndarray, k: int, still_codes: int = 2) -> np.ndarray:
    """The fill's luminance with its gain over the master replaced, on filled pixels the source holds still over the
    window [i-k, i+k], by the gain's median over that window. Everything else unchanged."""
    n = len(yf)
    g = np.where((al > 0) & (yf > 0) & (ym > 0), np.log2(np.maximum(yf, 1e-12) / np.maximum(ym, 1e-12)), np.nan)
    out = yf.copy()
    c16 = cd.astype(np.int16)
    for i in range(n):
        lo, hi = max(0, i - k), min(n, i + k + 1)
        win = c16[lo:hi]
        still = (np.abs(win - c16[i]).max(-1) <= still_codes).all(0)
        target = np.nanmedian(g[lo:hi], axis=0) if hi - lo > 1 else g[i]
        ok = still & (al[i] > 0) & np.isfinite(g[i]) & np.isfinite(target)
        out[i, ok] = ym[i, ok] * np.exp2(target[ok])
    return out


def measure(a) -> None:
    out = Path(a.cache)
    n = json.loads((out / "meta.json").read_text())["frames"]
    z = [np.load(out / f"f{i:05d}.npz") for i in range(n)]
    cd = np.stack([x["cd"] for x in z]); yf = np.stack([x["yf"] for x in z]); ym = np.stack([x["ym"] for x in z])
    al = np.stack([x["al"].astype(np.float32) for x in z])
    rows = {"master": gate_t(cd, ym), "fill": gate_t(cd, yf)}
    for k in a.windows:
        ys = settle(cd, yf, ym, al, k)
        changed = float(np.mean(np.abs(np.log2(np.maximum(ys, 1e-12)) - np.log2(np.maximum(yf, 1e-12)))[al > 0]))
        level = float(np.median(np.log2(np.maximum(ys[al > 0], 1e-12)) - np.log2(np.maximum(yf[al > 0], 1e-12))))
        rows[f"settle k={k}"] = gate_t(cd, ys) + (round(changed, 4), round(level, 4))
    lines = ["| Picture | T median (stops) | T p95 (stops) | pixels | mean change on fill | median level shift |",
             "| --- | --- | --- | --- | --- | --- |"]
    for name, r in rows.items():
        extra = f" | {r[3]} | {r[4]}" if len(r) > 3 else " | | "
        lines.append(f"| {name} | {r[0]:.4f} | {r[1]:.4f} | {r[2]}{extra} |")
    print("\n".join(lines))
    if a.out:
        Path(a.out).write_text("\n".join(lines) + "\n", encoding="utf-8")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("stage", choices=["cache", "measure"])
    ap.add_argument("--frames"); ap.add_argument("--master"); ap.add_argument("--fill")
    ap.add_argument("--cache", required=True)
    ap.add_argument("--budget", type=float, default=150.0)
    ap.add_argument("--windows", type=int, nargs="*", default=[2, 3, 4, 6])
    ap.add_argument("--out", default="")
    a = ap.parse_args(argv)
    (cache if a.stage == "cache" else measure)(a)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
