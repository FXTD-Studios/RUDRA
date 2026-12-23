"""B0 v2 on RUDRA's lossless master (registered first: configs/b0_master_flicker_1_5.json).

    .venv\\Scripts\\python.exe tools\\b0\\master.py render --manifest <bm1_fresh_manifest.jsonl> --v2 G:\\datasets\\b0_1_5_v2 --out G:\\datasets\\b0_1_5_v2_master
    .venv\\Scripts\\python.exe tools\\b0\\master.py score  --manifest <bm1_fresh_manifest.jsonl> --v2 G:\\datasets\\b0_1_5_v2 --out G:\\datasets\\b0_1_5_v2_master

render: B0 v2's own SDR movies (<v2>/<clip>.sdr.mkv, reused byte for byte) go through the same CLI and grade as B0 v2,
with --format ffv1rgb16 in place of hdr10: the same PQ Rec.2020 signal at 16 bits, no Y'CbCr, no 10-bit rounding, no
dither. Each render is timed (G13). Resumable.
score: the same PU21 scorer and QA meter as tools/b0/run.py, on the master. The meter's config must match B0 v2's.
Scored once. The summary sets each clip's master flicker beside its HDR10 flicker from B0 v2 (not re-scored).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import sys
import time
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(REPO), str(REPO / "tools"), str(REPO / "tools" / "b0")]
import run as b0  # noqa: E402

REG = REPO / "configs" / "b0_master_flicker_1_5.json"
BANDS = ("shadows", "midtones", "highlights", "clipped")
V2_QA_CONFIG_SHA = "9208946e6923f5115f1c374040c9ed9e4651fd4c08b45c8b06fbf80e08843261"


def sha256(p: Path) -> str:
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def render_one(a, r: dict, order: int) -> dict:
    name = b0.clip_name(r)
    out = a.out / f"{name}.master.mkv"
    tfile = a.out / f"{name}.time.json"
    if out.exists() and tfile.exists():
        return json.loads(tfile.read_text(encoding="utf-8"))
    src = a.v2 / f"{name}.sdr.mkv"
    if not src.exists():
        raise FileNotFoundError(f"B0 v2's SDR movie is missing: {src}")
    part = a.out / f"{name}.part.mkv"
    t0 = time.perf_counter()
    b0.run([str(a.cli), "video", "-", str(src), "--output", str(part), "--format", "ffv1rgb16", "--grade", str(b0.GRADE),
            "--input-transfer", "rec709", "--input-primaries", "rec709"])
    wall = time.perf_counter() - t0
    part.replace(out)
    t = {"clip": name, "frames": len(r["sdr_frames"]), "wall_s": round(wall, 3),
         "s_per_frame": round(wall / max(len(r["sdr_frames"]), 1), 4), "jobs": a.jobs, "started_order": order,
         "width_height": list(cv2.imread(r["sdr_frames"][0], cv2.IMREAD_UNCHANGED).shape[1::-1])}
    tfile.write_text(json.dumps(t) + "\n", encoding="utf-8")
    return t


def render(a) -> int:
    from concurrent.futures import ThreadPoolExecutor, as_completed
    a.out.mkdir(parents=True, exist_ok=True)
    todo = b0.clips(a.manifest)
    with ThreadPoolExecutor(max_workers=a.jobs) as pool:
        futs = [pool.submit(render_one, a, r, i) for i, r in enumerate(todo)]
        for n, fu in enumerate(as_completed(futs)):
            t = fu.result()
            print(f"[{n + 1}/{len(todo)}] {t['clip']} {t['s_per_frame']} s/frame", flush=True)
    return 0


def decode_master(movie: Path, w: int, h: int) -> np.ndarray:
    """Nits, Rec.2020, display-referred: ffv1rgb16 carries PQ codes in R'G'B' with no Y'CbCr (as tools/t3/diagnose.py)."""
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", str(movie), "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"],
                         capture_output=True, check=True, env=b0.cli_env()).stdout
    codes = np.frombuffer(raw, "<u2").reshape(-1, h, w, 3).astype(np.float64) / 65535.0
    return b0.pq_to_nits(codes)


def score_one(out_dir: Path, manifest: Path, r: dict) -> dict:
    """tools/b0/run.py score_one, line for line, with the master's decoder."""
    import step9_baselines as b9
    import step10_baselines as s10
    from pipeline import hdr_io
    from rudra.qa.hdr_qa import Encoding, QaMeter, load_config
    sentinel = json.loads((manifest.parent / "_ingest_config.json").read_text(encoding="utf-8"))
    storage = hdr_io.HDRStorage.from_dict(sentinel["storage"])
    name = b0.clip_name(r)
    movie = out_dir / f"{name}.master.mkv"
    if not movie.exists():
        return {"clip": name, "error": f"missing render: {movie}"}
    first = cv2.imread(r["sdr_frames"][0], cv2.IMREAD_UNCHANGED)
    h, w = first.shape[:2]
    out_nits = decode_master(movie, w, h)
    if len(out_nits) != len(r["hdr_frames"]):
        return {"clip": name, "error": f"{len(out_nits)} frames out for {len(r['hdr_frames'])} in"}
    meter = QaMeter(Encoding("rec2020", 1.0, "display"), load_config(None), None)
    pus = []
    for i, (sp, tp) in enumerate(zip(r["sdr_frames"], r["hdr_frames"])):
        codes8 = cv2.cvtColor(cv2.imread(sp, cv2.IMREAD_UNCHANGED)[..., :3], cv2.COLOR_BGR2RGB)
        truth = hdr_io.decode_hdr_u16(cv2.cvtColor(cv2.imread(tp, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB), storage)
        pred = out_nits[i] / storage.diffuse_white_nits
        codes = codes8.astype(np.float64) / 255.0
        py, ty = pred @ b9.W2020, (truth.astype(np.float64) @ s10.M709_2020.T.astype(np.float64)) @ b9.W2020
        k = s10.fit(py, ty, codes.max(-1))
        if k is not None:
            pus.append(b9.score(py * k, ty, codes.max(-1)))
        meter.add(out_nits[i].astype(np.float32), frame_number=i, source_codes=codes8)
    t = out_dir / f"{name}.time.json"
    return {"clip": name, "scene": str(r["scene_id"]).rsplit(":", 1)[-1], "frames": len(pus),
            "pu_-3ev": float(np.mean([p["pu_-3ev"] for p in pus])) if pus else None,
            "pu_+3ev": float(np.mean([p["pu_+3ev"] for p in pus])) if pus else None,
            "time": json.loads(t.read_text(encoding="utf-8")) if t.exists() else None,
            "qa": meter.report()}


def band_verdicts(qa: dict) -> dict:
    """Each band's still-pixel verdict: PASS, REVIEW, FAIL, or NOT_MEASURED when the meter could not measure it."""
    out = {b: "NOT_MEASURED" for b in BANDS}
    for c in qa.get("checks", []):
        cid = str(c.get("id", ""))
        if cid.startswith("temporal.still_p95."):
            b = cid.rsplit(".", 1)[-1]
            if b in out:
                out[b] = c.get("verdict", "NOT_MEASURED")
    return out


def band_p95(qa: dict) -> dict:
    spf = (((qa.get("measured") or {}).get("temporal") or {}).get("still_pixel_flicker") or {})
    return {b: (spf.get(b) or {}).get("p95") for b in BANDS}


def clip_flicker_verdict(v: dict) -> str:
    vals = set(v.values())
    if "FAIL" in vals:
        return "FAIL"
    if "REVIEW" in vals:
        return "REVIEW"
    if vals == {"NOT_MEASURED"}:
        return "NOT_MEASURED"
    return "PASS"


def gate(rows: list[dict]) -> dict:
    """The registered gate: PASS only if no clip FAILs a still-pixel band on the master."""
    per = {r["clip"]: clip_flicker_verdict(band_verdicts(r["qa"])) for r in rows if "qa" in r}
    counts = {k: sum(1 for v in per.values() if v == k) for k in ("PASS", "REVIEW", "FAIL", "NOT_MEASURED")}
    band_fail = {b: sum(1 for r in rows if "qa" in r and band_verdicts(r["qa"])[b] == "FAIL") for b in BANDS}
    return {"gate": "PASS" if counts["FAIL"] == 0 and per else "FAIL", "clips": counts, "band_fail": band_fail,
            "fail_clips": sorted(c for c, v in per.items() if v == "FAIL"),
            "review_clips": sorted(c for c, v in per.items() if v == "REVIEW")}


def score(a) -> int:
    from concurrent.futures import ProcessPoolExecutor
    reg = json.loads(REG.read_text(encoding="utf-8"))
    summary_path = a.out / "b0_master_summary.json"
    if summary_path.exists():
        print(f"{summary_path} exists: the master read is scored once", file=sys.stderr)
        return 1
    todo = b0.clips(a.manifest)
    with ProcessPoolExecutor(max_workers=a.jobs) as pool:
        rows = list(pool.map(score_one, [a.out] * len(todo), [a.manifest] * len(todo), todo))
    for row in rows:
        if "error" in row and row["error"].startswith("missing render"):
            print(row["error"], file=sys.stderr)
            return 1
    shas = {((r.get("qa") or {}).get("tool") or {}).get("config_sha256") for r in rows if "qa" in r}
    if shas != {V2_QA_CONFIG_SHA}:
        print(f"QA meter config differs from B0 v2's ({shas}): stopping, nothing written", file=sys.stderr)
        return 1
    v2 = {}
    for line in (a.v2 / "b0_scores.jsonl").read_text(encoding="utf-8").splitlines():
        if line.strip():
            x = json.loads(line)
            v2[x["clip"]] = x
    with open(a.out / "b0_master_scores.jsonl", "w", encoding="utf-8") as f:
        for row in rows:
            f.write(json.dumps(row) + "\n")
    ok = [r for r in rows if r.get("pu_-3ev") is not None]
    times = [r["time"] for r in rows if r.get("time")]
    compare = []
    for r in rows:
        if "qa" in r and r["clip"] in v2 and "qa" in v2[r["clip"]]:
            compare.append({"clip": r["clip"], "master": band_p95(r["qa"]), "hdr10": band_p95(v2[r["clip"]]["qa"]),
                            "master_verdicts": band_verdicts(r["qa"]), "hdr10_verdicts": band_verdicts(v2[r["clip"]]["qa"])})
    med = lambda xs: float(np.median(xs)) if xs else None  # noqa: E731
    summary = {
        "what": "B0 v2 read on RUDRA's lossless master (ffv1rgb16), registered in configs/b0_master_flicker_1_5.json",
        "registration_sha256": sha256(REG), "limit_stops": reg["pass_fail"]["limit_stops"],
        "cli_sha256": sha256(a.cli) if a.cli.exists() else None,
        "clips": len(rows), "scored": len(ok), "errors": [r for r in rows if "error" in r],
        "pu_-3ev_mean": float(np.mean([r["pu_-3ev"] for r in ok])) if ok else None,
        "pu_+3ev_mean": float(np.mean([r["pu_+3ev"] for r in ok])) if ok else None,
        "flicker": gate(rows),
        "median_p95_master_vs_hdr10": {b: {"master": med([c["master"][b] for c in compare if c["master"][b] is not None]),
                                           "hdr10": med([c["hdr10"][b] for c in compare if c["hdr10"][b] is not None])}
                                       for b in BANDS},
        "speed": {"renders": len(times), "jobs": a.jobs,
                  "s_per_frame_median": med([t["s_per_frame"] for t in times]),
                  "s_per_frame_p95": float(np.percentile([t["s_per_frame"] for t in times], 95)) if times else None,
                  "note": "wall time per CLI render with --jobs renders side by side on one PC; not single-render latency"},
    }
    (a.out / "b0_master_compare.jsonl").write_text("".join(json.dumps(c) + "\n" for c in compare), encoding="utf-8")
    summary_path.write_text(json.dumps(summary, indent=1) + "\n", encoding="utf-8")
    rep = REPO / "reports" / "b0"
    rep.mkdir(parents=True, exist_ok=True)
    (rep / "b0_master_summary.json").write_text(json.dumps(summary, indent=1) + "\n", encoding="utf-8")
    print(json.dumps(summary, indent=1))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("render", "score"))
    ap.add_argument("--manifest", type=Path, required=True)
    ap.add_argument("--v2", type=Path, required=True, help="B0 v2's folder: its SDR movies and b0_scores.jsonl")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--cli", type=Path, default=b0.CLI)
    ap.add_argument("--jobs", type=int, default=6)
    a = ap.parse_args(argv)
    return render(a) if a.cmd == "render" else score(a)


if __name__ == "__main__":
    sys.exit(main())
