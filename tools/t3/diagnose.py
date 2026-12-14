"""T3, step 0: where RUDRA 1.5's still-pixel flicker comes from, on development clips only (never BM1's test set).

    .venv\\Scripts\\python.exe tools\\t3\\diagnose.py --manifest G:\\datasets\\corpora\\rudra_1_5_mix2\\moves\\video_manifest_split.jsonl \
        --split val --clips 20 --out G:\\datasets\\t3_diagnose

Each clip (8-bit 4:2:0 FFV1, as B0 v2 feeds it) is rendered by the shipped CLI once per variant, each variant
switching off one suspect, and the QA meter measures still-pixel flicker per band on every render:
  shipped        the app's defaults (as B0 v2)
  no_clean       "clean_skies": false: no debanding, no temporal clean, no HDR10 dither
  no_static      --static-hold off
  bright_hold    --bright-hold on (row 20's hold, off as shipped)
  ffv1_out       --format ffv1rgb16: no Y'CbCr encode at all (no dither, no 10-bit rounding)
Writes <out>/diagnose.jsonl (one row per clip and variant) and prints the medians per band. No setting is chosen
here: this says which part moves the flicker, and the fix is registered before anything is scored on BM1.
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
import tempfile
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(REPO), str(REPO / "tools" / "b0")]
import run as b0  # noqa: E402  (cli_env, pq_to_nits, CLI, GRADE)

BASE = json.loads(b0.GRADE.read_text(encoding="utf-8"))
VARIANTS = {
    "shipped": (BASE, [], "hdr10"),
    "no_clean": ({**BASE, "clean_skies": False}, [], "hdr10"),
    "no_static": (BASE, ["--static-hold", "off"], "hdr10"),
    "bright_hold": (BASE, ["--bright-hold", "on"], "hdr10"),
    "ffv1_out": (BASE, [], "ffv1rgb16"),
    # 14 Dec 2026, round 2: the HDR10 encoder (x265, preset slow) at lower CRF than the shipped 12
    "crf8": (BASE, ["--crf", "8"], "hdr10"),
    "crf4": (BASE, ["--crf", "4"], "hdr10"),
}
# 14 Dec 2026, round 3: x265 options for dark areas, through RUDRA_X265_EXTRA (measurement only; see video_encode.cpp).
X265 = {
    "aq3": "aq-mode=3",
    "nosao": "no-sao=1",
    "aq3_nosao": "aq-mode=3:no-sao=1",
    "aq3_nosao_db": "aq-mode=3:no-sao=1:deblock=-1,-1",
    "aq3_nosao_psy": "aq-mode=3:no-sao=1:psy-rd=0:psy-rdoq=0",
}
for _k, _x in X265.items():
    VARIANTS[_k] = (BASE, [], "hdr10")
BANDS = ("shadows", "midtones", "highlights", "clipped")


def local(p: str) -> str:
    return p


def decode(movie: Path, fmt: str, w: int, h: int) -> np.ndarray:
    """Nits, Rec.2020, display-referred, as the QA meter reads B0."""
    if fmt == "hdr10":
        return b0.decode_hdr10(movie, w, h)
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", str(movie), "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"],
                         capture_output=True, check=True, env=b0.cli_env()).stdout
    codes = np.frombuffer(raw, "<u2").reshape(-1, h, w, 3).astype(np.float64) / 65535.0
    return b0.pq_to_nits(codes)   # ffv1rgb16 carries the same PQ Rec.2020 signal, without Y'CbCr


W709 = np.array([0.2126, 0.7152, 0.0722])
W2020 = np.array([0.2627, 0.6780, 0.0593])


def clipped_vs_truth(nits: np.ndarray, sdr: list, truth: list) -> dict:
    """At pixels clipped in the SDR (a channel at 255) whose source codes do not change between two frames: how much
    the output's luminance moves (stops, p95) and how much the truth's does at the same pixels. On a moving camera a
    clipped pixel can cover a changing scene, so output moving there is right as far as the truth moves too."""
    d_out, d_true = [], []
    for i in range(1, len(sdr)):
        a, b = sdr[i - 1], sdr[i]
        m = (a == b).all(-1) & (b.max(-1) == 255)
        if m.sum() < 20:
            continue
        lo = np.log2(np.maximum(nits[i] @ W2020, 1e-4)) - np.log2(np.maximum(nits[i - 1] @ W2020, 1e-4))
        lt = np.log2(np.maximum(truth[i] @ W709, 1e-6)) - np.log2(np.maximum(truth[i - 1] @ W709, 1e-6))
        d_out.append(np.abs(lo[m]))
        d_true.append(np.abs(lt[m]))
    if not d_out:
        return {"clip_out_p95": None, "clip_truth_p95": None, "clip_pixels": 0}
    o, t = np.concatenate(d_out), np.concatenate(d_true)
    return {"clip_out_p95": float(np.quantile(o, 0.95)), "clip_truth_p95": float(np.quantile(t, 0.95)), "clip_pixels": int(o.size)}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--manifest", type=Path, required=True)
    ap.add_argument("--split", default="val")
    ap.add_argument("--clips", type=int, default=20)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--variants", default=",".join(VARIANTS))
    a = ap.parse_args(argv)
    from rudra.qa.hdr_qa import Encoding, QaMeter, load_config

    from pipeline import hdr_io
    storage = hdr_io.HDRStorage.from_dict(json.loads((a.manifest.parent / "_ingest_config.json").read_text(encoding="utf-8"))["storage"])
    rows, seen = [], set()
    for line in a.manifest.read_text(encoding="utf-8").splitlines():
        r = json.loads(line) if line.strip() else None
        if r and r.get("split") == a.split and r["scene_id"] not in seen:
            seen.add(r["scene_id"])
            rows.append(r)
        if len(rows) >= a.clips:
            break
    a.out.mkdir(parents=True, exist_ok=True)
    log = open(a.out / "diagnose.jsonl", "a", encoding="utf-8")
    results = {v: {b: [] for b in BANDS} for v in a.variants.split(",")}
    for n, r in enumerate(rows):
        name = str(r["clip_id"]).replace(":", "_").replace("/", "_")
        src = a.out / f"{name}.sdr.mkv"
        if not src.exists():
            with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False, encoding="utf-8") as f:
                for p in r["sdr_frames"]:
                    f.write(f"file '{Path(p).as_posix()}'\nduration {1 / b0.FPS:.6f}\n")
                lst = f.name
            b0.run(["ffmpeg", "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", lst, "-r", str(b0.FPS),
                    "-vf", "scale=out_color_matrix=bt709:out_range=tv", "-c:v", "ffv1", "-pix_fmt", "yuv420p",
                    "-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", "-color_range", "tv",
                    str(src)])
            Path(lst).unlink()
        first = cv2.imread(r["sdr_frames"][0], cv2.IMREAD_UNCHANGED)
        h, w = first.shape[:2]
        sdr = [cv2.cvtColor(cv2.imread(p, cv2.IMREAD_UNCHANGED)[..., :3], cv2.COLOR_BGR2RGB) for p in r["sdr_frames"]]
        truth = [hdr_io.decode_hdr_u16(cv2.cvtColor(cv2.imread(p, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB), storage)
                 for p in r["hdr_frames"]]
        for v in a.variants.split(","):
            grade, flags, fmt = VARIANTS[v]
            gfile = a.out / f"grade_{v}.json"
            gfile.write_text(json.dumps(grade), encoding="utf-8")
            out = a.out / f"{name}.{v}.{'mov' if fmt == 'hdr10' else 'mkv'}"
            if not out.exists():
                part = out.with_name(out.stem + ".part" + out.suffix)
                cmd = [str(b0.CLI), "video", "-", str(src), "--output", str(part), "--format", fmt, "--grade", str(gfile),
                       "--input-transfer", "rec709", "--input-primaries", "rec709", *flags]
                env = b0.cli_env()
                env.pop("RUDRA_X265_EXTRA", None)
                if v in X265:
                    env["RUDRA_X265_EXTRA"] = X265[v]
                p = subprocess.run(cmd, capture_output=True, text=True, env=env)
                if p.returncode != 0:
                    raise RuntimeError(f"rudra-native failed ({p.returncode}): {p.stderr.strip()[-600:]}")
                part.replace(out)
            nits = decode(out, fmt, w, h)
            meter = QaMeter(Encoding("rec2020", 1.0, "display"), load_config(None), None)
            for i in range(len(nits)):
                meter.add(nits[i].astype(np.float32), frame_number=i, source_codes=sdr[i])
            fl = meter.report()["measured"]["temporal"]["still_pixel_flicker"]
            row = {"clip": name, "variant": v, **{b: fl[b]["p95"] for b in BANDS}, "pixels": {b: fl[b]["pixels"] for b in BANDS},
                   "bytes": out.stat().st_size, **clipped_vs_truth(nits, sdr, truth)}
            log.write(json.dumps(row) + "\n")
            log.flush()
            for b in BANDS:
                if fl[b]["p95"] is not None:
                    results[v][b].append(fl[b]["p95"])
        print(f"[{n + 1}/{len(rows)}] {name}", flush=True)
    import collections
    extra = collections.defaultdict(lambda: {"co": [], "ct": [], "bytes": []})
    for line in (a.out / "diagnose.jsonl").read_text(encoding="utf-8").splitlines():
        x = json.loads(line)
        if x.get("clip_out_p95") is not None:
            extra[x["variant"]]["co"].append(x["clip_out_p95"]); extra[x["variant"]]["ct"].append(x["clip_truth_p95"])
        if x.get("bytes"):
            extra[x["variant"]]["bytes"].append(x["bytes"])
    print("\nclipped and still in the SDR: output vs truth movement (median p95, stops), and file size")
    for v in results:
        e = extra[v]
        print(f"{v:12s} out {np.median(e['co']) if e['co'] else float('nan'):.3f}  truth {np.median(e['ct']) if e['ct'] else float('nan'):.3f}"
              f"  ({len(e['co'])} clips)   mean size {np.mean(e['bytes']) / 1e6 if e['bytes'] else float('nan'):.2f} MB")
    print("\nmedian still-pixel flicker p95 (stops), clips with still pixels in ()")
    print("variant      " + "".join(f"{b:>18s}" for b in BANDS))
    for v, d in results.items():
        print(f"{v:12s} " + "".join(f"{(np.median(d[b]) if d[b] else float('nan')):12.3f} ({len(d[b]):3d})" for b in BANDS))
    return 0


if __name__ == "__main__":
    sys.exit(main())
