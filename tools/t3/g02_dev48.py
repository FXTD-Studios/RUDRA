"""G02 shadow work on 48-frame development moves (RC1, 19 Dec 2026). Never reads BM1's test or competitor clips.

The test set's shadow FAILs are a tail of 48-frame ambientCG camera moves that the 9-frame mix2 val clips cannot show
(tools/t3/diagnose.py: master shadow p95 median 0.025 on 8 measured val clips, none over 0.10). This makes 48-frame
moves the same way BM1 did (pipeline/render_hdri_moves.py, configs/benchmark_hdr_v1/fresh_render.json's settings) from
Poly Haven panoramas, renders each through the CLI as B0 master did (8-bit 4:2:0 FFV1 in, --format ffv1rgb16 out, the
B0 grade), once per variant, and scores each render with B0 master's own scorer (QA meter, PU21) plus shadow-local
metrics against the HDR truth. Registration: configs/experiments/g02_dev48_1_5.json.

    python tools/t3/g02_dev48.py pick   --pano-dir G:/datasets/sources/polyhaven_skies_4k --out <list.txt>
    python tools/t3/g02_dev48.py render --manifest <moves>/manifest.jsonl --out <dir> --cli <rudra-native> [--fps 24 30 60]
                                        [--variant shipped shadow_filter] [--jobs 6]
    python tools/t3/g02_dev48.py score  --manifest <moves>/manifest.jsonl --out <dir> [--jobs 6]
    python tools/t3/g02_dev48.py ablate --manifest <moves>/manifest.jsonl --out <dir> --cli <rudra-native> [--jobs 6]
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
import tempfile
import time
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(REPO), str(REPO / "tools"), str(REPO / "tools" / "b0")]
import run as b0  # noqa: E402
import master as b0m  # noqa: E402

REG = REPO / "configs" / "experiments" / "g02_dev48_1_5.json"
VARIANTS = {"shipped": [], "shadow_filter": ["--shadow-filter", "on"], "no_clean": None, "no_static": ["--static-hold", "off"],
            "yuv444_in": []}   # amendment 1: the same 8-bit frames as 4:4:4 FFV1 (no chroma subsampling in the input)
BANDS = b0m.BANDS
W2020 = np.array([0.2627, 0.6780, 0.0593])


def pick(pano_dir: Path, count: int, seed: str) -> list[str]:
    """The registered panel: panoramas with ground (no *_puresky), ranked by sha256(seed + stem), lowest first."""
    stems = sorted(p.stem for p in pano_dir.glob("*.exr") if "puresky" not in p.stem.lower())
    return sorted(stems, key=lambda s: hashlib.sha256((seed + s).encode()).hexdigest())[:count]


def all_clips(manifest: Path) -> list[dict]:
    return [json.loads(x) for x in manifest.read_text(encoding="utf-8").splitlines() if x.strip()]


def grade_for(variant: str, work: Path) -> Path:
    base = json.loads(b0.GRADE.read_text(encoding="utf-8"))
    if variant != "no_clean":
        return b0.GRADE
    p = work / "grade_no_clean.json"
    p.write_text(json.dumps({**base, "clean_skies": False}), encoding="utf-8")
    return p


def sdr_movie(r: dict, out: Path, fps: int, pix_fmt: str = "yuv420p") -> Path:
    """B0 v2's input: the SDR frames as 8-bit 4:2:0 FFV1, BT.709 tags, at `fps` (4:4:4 for the yuv444_in variant)."""
    src = out / (f"{b0.clip_name(r)}.{fps}.sdr.mkv" if pix_fmt == "yuv420p" else f"{b0.clip_name(r)}.{fps}.{pix_fmt}.sdr.mkv")
    if src.exists():
        return src
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False, encoding="utf-8") as f:
        for p in r["sdr_frames"]:
            f.write(f"file '{Path(p).as_posix()}'\nduration {1 / fps:.6f}\n")
        lst = f.name
    part = src.with_suffix(".part.mkv")
    b0.run(["ffmpeg", "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", lst, "-r", str(fps),
            "-vf", "scale=out_color_matrix=bt709:out_range=tv", "-c:v", "ffv1", "-pix_fmt", pix_fmt,
            "-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", "-color_range", "tv", str(part)])
    Path(lst).unlink()
    part.replace(src)
    return src


def render_one(cli: Path, r: dict, out: Path, fps: int, variant: str) -> dict:
    name = f"{b0.clip_name(r)}.{fps}.{variant}"
    movie, tfile = out / f"{name}.master.mkv", out / f"{name}.time.json"
    if movie.exists() and tfile.exists():
        return json.loads(tfile.read_text(encoding="utf-8"))
    src = sdr_movie(r, out, fps, "yuv444p" if variant == "yuv444_in" else "yuv420p")
    part = out / f"{name}.part.mkv"
    t0 = time.perf_counter()
    b0.run([str(cli), "video", "-", str(src), "--output", str(part), "--format", "ffv1rgb16",
            "--grade", str(grade_for(variant, out)), "--input-transfer", "rec709", "--input-primaries", "rec709",
            *(VARIANTS[variant] or [])])
    part.replace(movie)
    t = {"render": name, "wall_s": round(time.perf_counter() - t0, 3)}
    tfile.write_text(json.dumps(t) + "\n", encoding="utf-8")
    return t


def render(a) -> int:
    from concurrent.futures import ThreadPoolExecutor, as_completed
    a.out.mkdir(parents=True, exist_ok=True)
    jobs = [(r, fps, v) for r in all_clips(a.manifest) for fps in a.fps for v in a.variant]
    with ThreadPoolExecutor(max_workers=a.jobs) as pool:
        futs = [pool.submit(render_one, a.cli, r, a.out, fps, v) for r, fps, v in jobs]
        for n, fu in enumerate(as_completed(futs)):
            print(f"[{n + 1}/{len(jobs)}] {fu.result()['render']}", flush=True)
    return 0


def decode_codes(movie: Path, w: int, h: int) -> np.ndarray:
    """b0m.decode_master's ffmpeg read, kept as uint16 codes."""
    import subprocess
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", str(movie), "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"],
                         capture_output=True, check=True, env=b0.cli_env()).stdout
    return np.frombuffer(raw, "<u2").reshape(-1, h, w, 3)


def score_one(out: Path, manifest: Path, r: dict, fps: int, variant: str) -> dict:
    """B0 master's scorer (QA meter and PU21, line for line), plus shadow-local metrics against the truth: the mean
    absolute log2 error over shadow pixels (SDR max code 1-63) and the p95 of the frame-to-frame change of that error
    where the truth moves by more than 0.10 stop (a trail or a lag shows there)."""
    import step9_baselines as b9
    import step10_baselines as s10
    from pipeline import hdr_io
    from rudra.qa.hdr_qa import Encoding, QaMeter, load_config
    storage = hdr_io.HDRStorage.from_dict(json.loads((manifest.parent / "_ingest_config.json").read_text("utf-8"))["storage"])
    name = f"{b0.clip_name(r)}.{fps}.{variant}"
    movie = out / f"{name}.master.mkv"
    if not movie.exists():
        return {"render": name, "error": "missing render"}
    h, w = cv2.imread(r["sdr_frames"][0], cv2.IMREAD_UNCHANGED).shape[:2]
    raw = decode_codes(movie, w, h)   # uint16 PQ codes; each frame converted to nits as it is read (memory)
    meter = QaMeter(Encoding("rec2020", 1.0, "display"), load_config(None), None)
    pus, level, motion = [], [], []
    prev_err = prev_tlog = None
    for i, (sp, tp) in enumerate(zip(r["sdr_frames"], r["hdr_frames"], strict=True)):
        codes8 = cv2.cvtColor(cv2.imread(sp, cv2.IMREAD_UNCHANGED)[..., :3], cv2.COLOR_BGR2RGB)
        truth = hdr_io.decode_hdr_u16(cv2.cvtColor(cv2.imread(tp, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB), storage)
        nits = b0.pq_to_nits(raw[i].astype(np.float64) / 65535.0)   # b0m.decode_master's conversion, per frame
        pred = nits / storage.diffuse_white_nits
        codes = codes8.astype(np.float64) / 255.0
        py, ty = pred @ b9.W2020, (truth.astype(np.float64) @ s10.M709_2020.T.astype(np.float64)) @ b9.W2020
        k = s10.fit(py, ty, codes.max(-1))
        if k is not None:
            pus.append(b9.score(py * k, ty, codes.max(-1)))
        meter.add(nits.astype(np.float32), frame_number=i, source_codes=codes8)
        top = codes8.max(-1)
        shadow = (top >= 1) & (top < 64)
        tlog = np.log2(np.maximum(ty, 1e-6))
        err = np.log2(np.maximum(py, 1e-6)) - tlog
        level.append(np.abs(err[shadow]))
        if prev_err is not None:
            moving = shadow & (np.abs(tlog - prev_tlog) > 0.10)
            motion.append(np.abs(err[moving] - prev_err[moving]))
        prev_err, prev_tlog = err, tlog
    lv, mo = np.concatenate(level), np.concatenate(motion) if motion else np.zeros(0)
    qa = meter.report()
    return {"render": name, "clip": b0.clip_name(r), "fps": fps, "variant": variant,
            "pu_-3ev": float(np.mean([p["pu_-3ev"] for p in pus])) if pus else None,
            "pu_+3ev": float(np.mean([p["pu_+3ev"] for p in pus])) if pus else None,
            "verdict": b0m.band_verdicts(qa), "p95": b0m.band_p95(qa),
            "shadow_level_mae": float(lv.mean()) if lv.size else None, "shadow_level_n": int(lv.size),
            "shadow_motion_p95": float(np.quantile(mo, .95)) if mo.size >= 1000 else None, "shadow_motion_n": int(mo.size),
            "qa": qa}


def score(a) -> int:
    from concurrent.futures import ProcessPoolExecutor
    rows_path = a.out / "g02_dev48_scores.jsonl"
    done = set()
    if rows_path.exists():
        done = {json.loads(x)["render"] for x in rows_path.read_text("utf-8").splitlines() if x.strip()}
    todo = [(r, fps, v) for r in all_clips(a.manifest) for fps in a.fps for v in a.variant
            if f"{b0.clip_name(r)}.{fps}.{v}" not in done]
    with ProcessPoolExecutor(max_workers=a.jobs) as pool, rows_path.open("a", encoding="utf-8") as f:
        futs = [pool.submit(score_one, a.out, getattr(a, "manifest_full", a.manifest), r, fps, v) for r, fps, v in todo]
        for fu in futs:
            row = fu.result()
            row.pop("qa", None) if not a.keep_qa else None
            f.write(json.dumps(row, allow_nan=False) + "\n")
            f.flush()
            print(row["render"], row.get("verdict", {}).get("shadows"), row.get("p95", {}).get("shadows"), flush=True)
    return 0


def ablate(a) -> int:
    """Phase A: every clip whose shipped shadow band FAILs at 24 fps, and as many passing clips with a measured shadow
    band (the lowest sha256 of the clip name first), each rendered and scored once per suspect variant."""
    rows = [json.loads(x) for x in (a.out / "g02_dev48_scores.jsonl").read_text("utf-8").splitlines() if x.strip()]
    shipped = {r["clip"]: r for r in rows if r.get("variant") == "shipped" and r.get("fps") == 24 and "verdict" in r}
    fails = sorted(c for c, r in shipped.items() if r["verdict"]["shadows"] == "FAIL")
    passes = sorted((c for c, r in shipped.items() if r["verdict"]["shadows"] == "PASS"),
                    key=lambda c: hashlib.sha256(c.encode()).hexdigest())[:max(len(fails), 4)]
    chosen = set(fails) | set(passes)
    (a.out / "g02_phase_a_clips.json").write_text(json.dumps({"fail": fails, "control": passes}, indent=1), "utf-8")
    print(f"phase A: {len(fails)} failing, {len(passes)} control clips", flush=True)
    sub = a.out / "phase_a_manifest.jsonl"
    sub.write_text("".join(json.dumps(r) + "\n" for r in all_clips(a.manifest) if b0.clip_name(r) in chosen), "utf-8")
    a.manifest_full, a.manifest, a.fps = a.manifest, sub, [24]
    a.variant = a.ablate_variants
    render(a)
    return score(a)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("pick", "render", "score", "ablate"))
    ap.add_argument("--pano-dir", type=Path)
    ap.add_argument("--count", type=int, default=48)
    ap.add_argument("--seed", default="g02-dev48-20261219")
    ap.add_argument("--manifest", type=Path)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--cli", type=Path, default=b0.CLI if hasattr(b0, "CLI") else None)
    ap.add_argument("--fps", type=int, nargs="+", default=[24])
    ap.add_argument("--variant", nargs="+", default=["shipped"], choices=list(VARIANTS))
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--keep-qa", action="store_true")
    ap.add_argument("--ablate-variants", nargs="+", default=["shadow_filter", "no_clean", "no_static"], choices=list(VARIANTS))
    a = ap.parse_args(argv)
    if a.cmd == "pick":
        names = pick(a.pano_dir, a.count, a.seed)
        a.out.write_text("\n".join(names) + "\n", encoding="utf-8")
        print(f"{len(names)} panoramas -> {a.out}")
        return 0
    return {"render": render, "score": score, "ablate": ablate}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
