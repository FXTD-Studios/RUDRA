"""Step 6 of the 1.5 plan: the fill flicker the per-region fallback misses (04, analytic: T 0.226 stop, limit 0.10).

The flicker on 04 is steady pumping: the fill's level rises and falls over several frames on pixels the source holds
still, so the one-frame spike test (flickering_regions: a jump INTO and OUT OF a frame) never fires. This study
tries a settle pass after the fill: on pixels the source clips and holds still over a window of frames, the fill's
gain over the master (log2 of fill luminance / master luminance) is replaced by its median over that window, so the
fill keeps its level and detail but stops pumping. Only filled pixels change (rudra.generated > 0), so gate O holds.

  cache   pass 1: the shot's clipped pixels (source max code >= 245 on any frame) from the PNG stills;
          pass 2: per frame, on those pixels only: the source codes, the fill's and the master's luminance, and
          rudra.generated, from scanline EXRs (requires OpenEXR). Resumable with the same inputs.
  measure gate T as shot_gates.py measures it (pixels the source clips, max code >= 250, and holds still within 2
          codes: p95 of the frame-to-frame |change| in stops), before and after the settle, for several windows

    python tools/settle_fill_study.py cache   --frames <PNGs> --master <EXRs> --fill <EXRs> --cache <dir>
    python tools/settle_fill_study.py measure --cache <dir> [--windows 2 3 4 6]
"""
from __future__ import annotations

import argparse
import json
import re
import sys
import time
from pathlib import Path

import cv2
import numpy as np

if __package__:
    from .settle_fill_io import LUMA, read_exr
else:
    from settle_fill_io import LUMA, read_exr


def codes(p: Path) -> np.ndarray:
    im = cv2.imread(str(p), cv2.IMREAD_UNCHANGED)[..., :3][..., ::-1]
    return im.astype(np.float32) / (65535.0 if im.dtype == np.uint16 else 255.0)


def frame_paths(folder: Path, extension: str) -> dict[int, Path]:
    paths = {}
    for path in folder.glob(f"*.{extension}"):
        digits = re.findall(r"[0-9]+", path.stem)
        if not digits:
            sys.exit(f"{path}: no frame index")
        index = int(digits[-1])
        if index in paths:
            sys.exit(f"{path}: duplicate frame index {index} (also {paths[index]})")
        paths[index] = path
    return paths


def frame_input(path: Path) -> list:
    stat = path.stat()
    return [str(path.resolve()), stat.st_size, stat.st_mtime_ns]


def cache(a) -> None:
    source, master, fill = (frame_paths(folder, ext) for folder, ext in
                            ((a.frames, "png"), (a.master, "exr"), (a.fill, "exr")))
    indices = sorted(fill)
    if not indices or source.keys() != fill.keys() or master.keys() != fill.keys():
        sys.exit("source, master and fill must have the same nonempty set of frame indices")
    if indices[-1] - indices[0] + 1 != len(indices):
        sys.exit("source, master and fill are missing frames within their index range")

    inputs = [[index, *(frame_input(paths[index]) for paths in (source, master, fill))] for index in indices]
    out = Path(a.cache)
    out.mkdir(parents=True, exist_ok=True)
    t0 = time.monotonic()
    sel_p = out / "pixels.npy"
    meta_p = out / "meta.json"
    if meta_p.exists():
        meta = json.loads(meta_p.read_text())
        if meta.get("inputs") != inputs or not sel_p.exists():
            sys.exit("cache inputs differ or the pixel selection is missing; use a new cache directory")
    else:
        if any(out.iterdir()):
            sys.exit("cache directory is not empty and has no metadata; use a new cache directory")
        union = None
        for index in indices:
            top = codes(source[index]).max(-1) >= 245 / 255
            union = top if union is None else union | top
        np.save(sel_p, np.flatnonzero(union))
        meta = {"inputs": inputs, "shape": list(union.shape)}
        meta_p.write_text(json.dumps(meta))
        print(f"pixels: {int(union.sum())} of {union.size}")
    shape = tuple(meta["shape"])
    sel = np.load(sel_p)
    done = 0
    for index in indices:
        f = out / f"f{index:05d}.npz"
        if f.exists():
            continue
        if time.monotonic() - t0 > a.budget:
            break
        cd = codes(source[index])
        filled, ex = read_exr(fill[index])
        original, _ = read_exr(master[index])
        al = ex.get("rudra.generated")
        al = np.zeros(shape, np.float32) if al is None else al
        if any(x.shape != (*shape, 3) for x in (cd, filled, original)) or al.shape != shape:
            sys.exit(f"frame {index}: source, master and fill must match the cached pixel dimensions")
        tmp = f.with_suffix(".tmp.npz")
        np.savez_compressed(tmp, frame_index=index, cd=np.rint(cd.reshape(-1, 3)[sel] * 255).astype(np.uint8),
                            yf=(filled.reshape(-1, 3)[sel] @ LUMA).astype(np.float32),
                            ym=(original.reshape(-1, 3)[sel] @ LUMA).astype(np.float32),
                            al=al.reshape(-1)[sel].astype(np.float16))
        tmp.replace(f)
        done += 1
    left = sum(1 for index in indices if not (out / f"f{index:05d}.npz").exists())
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
    inputs = json.loads((out / "meta.json").read_text()).get("inputs")
    if not inputs:
        sys.exit("cache has no frame index manifest; rebuild it in a new directory")
    measurements = []
    for index, *_ in inputs:
        f = out / f"f{index:05d}.npz"
        if not f.is_file():
            sys.exit(f"frame {index} has not been cached; run cache again to finish")
        with np.load(f) as frame:
            if "frame_index" not in frame or frame["frame_index"].item() != index:
                sys.exit(f"{f}: cached frame index does not match {index}")
            measurements.append(tuple(frame[key] for key in ("cd", "yf", "ym", "al")))
    cd, yf, ym, al = (np.stack(field) for field in zip(*measurements))
    al = al.astype(np.float32)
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
    ap.add_argument("--frames", type=Path)
    ap.add_argument("--master", type=Path)
    ap.add_argument("--fill", type=Path)
    ap.add_argument("--cache", required=True)
    ap.add_argument("--budget", type=float, default=150.0)
    ap.add_argument("--windows", type=int, nargs="*", default=[2, 3, 4, 6])
    ap.add_argument("--out", default="")
    a = ap.parse_args(argv)
    if a.stage == "cache" and not all((a.frames, a.master, a.fill)):
        ap.error("cache requires --frames, --master and --fill")
    (cache if a.stage == "cache" else measure)(a)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
