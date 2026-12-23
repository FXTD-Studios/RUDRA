"""B0: shipped RUDRA 1.5 on BM1's frozen test clips, scored once, as the baseline every 1.5 change is held to.

    .venv\\Scripts\\python.exe tools\\b0\\run.py render --manifest <bm1_fresh_manifest.jsonl> --out G:\\datasets\\b0_1_5
    .venv\\Scripts\\python.exe tools\\b0\\run.py score  --manifest <bm1_fresh_manifest.jsonl> --out G:\\datasets\\b0_1_5

render: each test clip's SDR frames become a lossless movie (FFV1, 8-bit 4:2:0 by default, BT.709 tags, 24 fps) that the shipped
CLI (build\\native_gate_b\\cli\\Release\\rudra-native.exe video -) turns into HDR10 on the analytic route with the
app's default Source (configs/b0_grade_1_5.json). Resumable.
score: each output is decoded (PQ, Rec.2020, nits) and held to the HDR truth (pipeline/hdr_io, linear Rec.709, 1.0 = 203 nits):
luminance PU21-PSNR at -3 and +3 EV after one exposure fitted on codes 40-110 (the Step 9-17 scorer), and the QA
meter (rudra/qa/hdr_qa.py) on the output for flicker per band. Writes b0_scores.jsonl and b0_summary.json beside
the renders; reports/b0/ gets a copy. Scored once: the summary refuses to be written over.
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
sys.path[:0] = [str(REPO), str(REPO / "tools")]
SPLIT = REPO / "configs" / "benchmark_hdr_v1" / "fresh_split.json"
CLI = REPO / "build" / "native_gate_b" / "cli" / "Release" / "rudra-native.exe"
# The analytic route with the app's default Source (the BT.1886 shoulder); the CLI's own default is plain BT.1886, and
# without "analytic" it asks for a model. Auto's per-shot Reinhard pick (row 72) runs in the app only, so B0 is the default.
GRADE = REPO / "configs" / "b0_grade_1_5.json"
FPS = 24


def clips(manifest: Path, split: str = "test") -> list[dict]:
    scenes = set(json.loads(SPLIT.read_text(encoding="utf-8"))[split])
    out = []
    for line in manifest.read_text(encoding="utf-8").splitlines():
        if line.strip():
            r = json.loads(line)
            name = str(r["scene_id"]).rsplit(":", 1)[-1]
            if name in scenes:
                out.append(r)
    return out


def clip_name(r: dict) -> str:
    return str(r["clip_id"]).replace(":", "_").replace("/", "_")


def cli_env() -> dict:
    """The PATH the shipped CLI needs on Windows (exit 0xC0000135 is a DLL not found), as scripts/BUILD_TEST_RUN_1_5.cmd
    sets it: the build's own DLL folders and the bundled ffmpeg first, conda's folders taken off."""
    import os
    b = REPO / "build" / "native_gate_b"
    first = [b / "app" / "Release" / "ffmpeg", b / "app" / "Release", b / "cli" / "Release",
             REPO / "tmp" / "native_deps" / "opencv-4.10.0" / "opencv" / "build" / "x64" / "vc16" / "bin",
             REPO / "tmp" / "native_deps" / "ocio-2.5.2" / "bin",
             REPO / "tmp" / "native_deps" / "Qt" / "6.8.3" / "msvc2022_64" / "bin"]
    rest = [p for p in os.environ.get("PATH", "").split(os.pathsep)
            if p and not any(t in p.lower() for t in ("anaconda", "miniconda", "miniforge", "mambaforge", "conda\\envs"))]
    env = dict(os.environ)
    env["PATH"] = os.pathsep.join([str(p) for p in first if p.exists()] + rest)
    env.pop("CONDA_PREFIX", None)
    return env


def run(cmd: list[str]) -> None:
    p = subprocess.run(cmd, capture_output=True, text=True, env=cli_env())
    if p.returncode != 0:
        hint = " (0xC0000135: a DLL was not found; see cli_env)" if p.returncode in (3221225781, -1073741515) else ""
        raise RuntimeError(f"{cmd[0]} failed ({p.returncode}){hint}: {p.stderr.strip()[-600:]}")


def render_one(a, r: dict) -> str:
    name = clip_name(r)
    out = a.out / f"{name}.hdr10.mov"
    if out.exists():
        return name
    src = a.out / f"{name}.sdr.mkv"
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False, encoding="utf-8") as f:
        for p in r["sdr_frames"]:
            f.write(f"file '{Path(p).as_posix()}'\nduration {1 / FPS:.6f}\n")
        lst = f.name
    run(["ffmpeg", "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", lst, "-r", str(FPS),
         "-vf", "scale=out_color_matrix=bt709:out_range=tv", "-c:v", "ffv1", "-pix_fmt", a.pix_fmt,
         "-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", "-color_range", "tv", str(src)])
    Path(lst).unlink()
    part = out.with_suffix(".part.mov")
    run([str(a.cli), "video", "-", str(src), "--output", str(part), "--format", "hdr10", "--grade", str(GRADE),
         "--input-transfer", "rec709", "--input-primaries", "rec709"])   # the renders' SDR is Rec.709 / BT.1886
    part.replace(out)
    return name


def render(a) -> int:
    """13 Dec 2026: --jobs clips at once. The analytic master is CPU-only by design (no GPU path), so the time is won by
    running several CLI processes side by side; each output is the same as when run alone."""
    from concurrent.futures import ThreadPoolExecutor, as_completed
    a.out.mkdir(parents=True, exist_ok=True)
    todo = clips(a.manifest)
    with ThreadPoolExecutor(max_workers=a.jobs) as pool:
        futs = [pool.submit(render_one, a, r) for r in todo]
        for n, fu in enumerate(as_completed(futs)):
            print(f"[{n + 1}/{len(todo)}] {fu.result()}", flush=True)
    return 0


def pq_to_nits(code: np.ndarray) -> np.ndarray:
    m1, m2, c1, c2, c3 = 2610 / 16384, 2523 / 32, 3424 / 4096, 2413 / 128, 2392 / 128
    p = np.power(np.clip(code, 0, 1), 1 / m2)
    return 10000.0 * np.power(np.maximum(p - c1, 0) / (c2 - c3 * p), 1 / m1)


def decode_hdr10(movie: Path, w: int, h: int) -> np.ndarray:
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", str(movie), "-f", "rawvideo", "-pix_fmt", "rgb48le",
                          "-vf", "scale=in_color_matrix=bt2020:in_range=tv:out_range=full", "-"],
                         capture_output=True, check=True).stdout
    codes = np.frombuffer(raw, "<u2").reshape(-1, h, w, 3).astype(np.float64) / 65535.0
    return pq_to_nits(codes)


def score_one(out_dir: Path, manifest: Path, r: dict) -> dict:
    import step9_baselines as b9
    import step10_baselines as s10
    from pipeline import hdr_io
    from rudra.qa.hdr_qa import Encoding, QaMeter, load_config
    sentinel = json.loads((manifest.parent / "_ingest_config.json").read_text(encoding="utf-8"))
    storage = hdr_io.HDRStorage.from_dict(sentinel["storage"])
    name = clip_name(r)
    movie = out_dir / f"{name}.hdr10.mov"
    if not movie.exists():
        return {"clip": name, "error": f"missing render: {movie}"}
    first = cv2.imread(r["sdr_frames"][0], cv2.IMREAD_UNCHANGED)
    h, w = first.shape[:2]
    out_nits = decode_hdr10(movie, w, h)
    if len(out_nits) != len(r["hdr_frames"]):
        return {"clip": name, "error": f"{len(out_nits)} frames out for {len(r['hdr_frames'])} in"}
    meter = QaMeter(Encoding("rec2020", 1.0, "display"), load_config(None), None)
    pus = []
    for i, (sp, tp) in enumerate(zip(r["sdr_frames"], r["hdr_frames"])):
        codes8 = cv2.cvtColor(cv2.imread(sp, cv2.IMREAD_UNCHANGED)[..., :3], cv2.COLOR_BGR2RGB)
        truth = hdr_io.decode_hdr_u16(cv2.cvtColor(cv2.imread(tp, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB), storage)
        pred = out_nits[i] / storage.diffuse_white_nits     # 1.0 = 203 nits, as the truth
        codes = codes8.astype(np.float64) / 255.0
        # the truth is the panorama's own linear Rec.709 (the moves corpus' plate_primaries); HDR10 is Rec.2020
        py, ty = pred @ b9.W2020, (truth.astype(np.float64) @ s10.M709_2020.T.astype(np.float64)) @ b9.W2020
        k = s10.fit(py, ty, codes.max(-1))
        if k is not None:
            pus.append(b9.score(py * k, ty, codes.max(-1)))
        meter.add(out_nits[i].astype(np.float32), frame_number=i, source_codes=codes8)
    row = {"clip": name, "scene": str(r["scene_id"]).rsplit(":", 1)[-1], "frames": len(pus),
           "pu_-3ev": float(np.mean([p["pu_-3ev"] for p in pus])) if pus else None,
           "pu_+3ev": float(np.mean([p["pu_+3ev"] for p in pus])) if pus else None,
           "qa": meter.report()}
    print(name, row["pu_-3ev"], row["pu_+3ev"], flush=True)
    return row


def score(a) -> int:
    import step9_baselines as b9
    import step10_baselines as s10
    from pipeline import hdr_io
    from rudra.qa.hdr_qa import Encoding, QaMeter, load_config

    summary_path = a.out / "b0_summary.json"
    if summary_path.exists():
        print(f"{summary_path} exists: B0 is scored once", file=sys.stderr)
        return 1
    sentinel = json.loads((a.manifest.parent / "_ingest_config.json").read_text(encoding="utf-8"))
    storage = hdr_io.HDRStorage.from_dict(sentinel["storage"])
    from concurrent.futures import ProcessPoolExecutor
    todo = clips(a.manifest)
    with ProcessPoolExecutor(max_workers=a.jobs) as pool:
        rows = list(pool.map(score_one, [a.out] * len(todo), [a.manifest] * len(todo), todo))
    for row in rows:
        if "error" in row and row["error"].startswith("missing render"):
            print(row["error"], file=sys.stderr)
            return 1
    with open(a.out / "b0_scores.jsonl", "w", encoding="utf-8") as f:
        for row in rows:
            f.write(json.dumps(row) + "\n")
    ok = [r for r in rows if r.get("pu_-3ev") is not None]
    summary = {"what": "B0: shipped RUDRA 1.5 (rudra-native video -, defaults, HDR10) on BM1's frozen test clips",
               "input": "lossless FFV1 movies of the SDR frames; pixel format as rendered (see run.py --pix-fmt)",
               "clips": len(rows), "scored": len(ok), "errors": [r for r in rows if "error" in r],
               "pu_-3ev_mean": float(np.mean([r["pu_-3ev"] for r in ok])) if ok else None,
               "pu_+3ev_mean": float(np.mean([r["pu_+3ev"] for r in ok])) if ok else None}
    summary_path.write_text(json.dumps(summary, indent=1) + "\n", encoding="utf-8")
    rep_dir = REPO / "reports" / "b0"
    rep_dir.mkdir(parents=True, exist_ok=True)
    (rep_dir / f"b0_summary_{a.out.name}.json").write_text(json.dumps(summary, indent=1) + "\n", encoding="utf-8")
    print(json.dumps(summary, indent=1))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("render", "score"))
    ap.add_argument("--manifest", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--cli", type=Path, default=CLI)
    # 13 Dec 2026, B0 v2: yuv420p, 8 bits as users' SDR is, so the shipped 8-bit path runs (clean skies' debanding).
    # v1 used yuv444p10le, which RUDRA reads as a 10-bit source: no debanding, a path most users never take.
    ap.add_argument("--pix-fmt", default="yuv420p", choices=("yuv420p", "yuv444p10le"))
    ap.add_argument("--jobs", type=int, default=6, help="clips at once (CPU processes); outputs are the same as with 1")
    a = ap.parse_args(argv)
    return render(a) if a.cmd == "render" else score(a)


if __name__ == "__main__":
    sys.exit(main())
