"""G02, shadow band: which part of RUDRA's own processing makes the master's shadow flicker (development clips only).

    .venv\\Scripts\\python.exe tools\\t3\\shadow_diagnose.py run --manifest G:\\datasets\\corpora\\rudra_1_5_mix2\\moves\\video_manifest_split.jsonl \
        --out G:\\datasets\\t3_shadow_diagnose --jobs 6
    .venv\\Scripts\\python.exe tools\\t3\\shadow_diagnose.py report --out G:\\datasets\\t3_shadow_diagnose

Why: B0's lossless master failed the shadow band on 9 BM1 test clips (0.11-0.73 stop, reports/b0/B0_MASTER_RESULTS.md),
mostly ACES 1 / AgX / camera-log / Hable looks, five with no compression in the SDR. The test set is not touched again:
this runs on the mix2 val split (dev), the clips made with those four looks.

Every render is lossless (--format ffv1rgb16), so no encoder or dither is in the picture. Each variant switches one
suspect off or changes one setting from the shipped defaults (configs/b0_grade_1_5.json, CLI defaults):
  shipped      as B0's master
  no_clean     "clean_skies": false (no debanding, no temporal denoise of the 8-bit source)
  no_static    --static-hold off (the per-pixel gain hold on still source pixels)
  ts0          --temporal-smoothing 0 (per-frame values: shadow weight, residual scale, curve, anchor; not held)
  ts1          --temporal-smoothing 1 (held four times longer than the shipped 0.25 s)
  no_cut       --cut-threshold 1 (no detected cuts, so the holds are never reset inside a clip)
Nothing is chosen here. A fix found this way is registered with its test before anything is scored on BM1.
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
sys.path[:0] = [str(REPO), str(REPO / "tools"), str(REPO / "tools" / "b0")]
import run as b0  # noqa: E402

BASE = json.loads(b0.GRADE.read_text(encoding="utf-8"))
VARIANTS = {
    "shipped": (BASE, []),
    "no_clean": ({**BASE, "clean_skies": False}, []),
    "no_static": (BASE, ["--static-hold", "off"]),
    "ts0": (BASE, ["--temporal-smoothing", "0"]),
    "ts1": (BASE, ["--temporal-smoothing", "1"]),
    "no_cut": (BASE, ["--cut-threshold", "1"]),
}
LOOKS = ("aces1", "agx", "camera_log", "hable")
BANDS = ("shadows", "midtones", "highlights", "clipped")


def meta_of(r: dict, manifest: Path) -> dict:
    f = r["sdr_frames"][0].replace("\\", "/").split("/")[-1].replace(".png", ".json")
    return json.loads((manifest.parent / "meta" / f).read_text(encoding="utf-8"))


def pick(manifest: Path, split: str, looks=LOOKS) -> list[dict]:
    out = []
    for line in manifest.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        r = json.loads(line)
        if r.get("split") != split:
            continue
        look = meta_of(r, manifest)["sdr_render"]["path"]
        if look in looks:
            out.append({**r, "_look": look})
    return out


def name_of(r: dict) -> str:
    return str(r["clip_id"]).replace(":", "_").replace("/", "_")


def sdr_movie(out: Path, r: dict) -> Path:
    """The clip as B0 feeds it: 8-bit 4:2:0 FFV1, BT.709 tags (tools/b0/run.py render_one)."""
    src = out / f"{name_of(r)}.sdr.mkv"
    if src.exists():
        return src
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False, encoding="utf-8") as f:
        for p in r["sdr_frames"]:
            f.write(f"file '{Path(p).as_posix()}'\nduration {1 / b0.FPS:.6f}\n")
        lst = f.name
    part = src.with_suffix(".part.mkv")
    b0.run(["ffmpeg", "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", lst, "-r", str(b0.FPS),
            "-vf", "scale=out_color_matrix=bt709:out_range=tv", "-c:v", "ffv1", "-pix_fmt", "yuv420p",
            "-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", "-color_range", "tv", str(part)])
    Path(lst).unlink()
    part.replace(src)
    return src


def render(a, r: dict, v: str) -> Path:
    grade, flags = VARIANTS[v]
    out = a.out / f"{name_of(r)}.{v}.mkv"
    if out.exists():
        return out
    gfile = a.out / f"grade_{v}.json"
    if not gfile.exists():
        gfile.write_text(json.dumps(grade), encoding="utf-8")
    part = out.with_name(out.stem + ".part.mkv")
    b0.run([str(b0.CLI), "video", "-", str(sdr_movie(a.out, r)), "--output", str(part), "--format", "ffv1rgb16",
            "--grade", str(gfile), "--input-transfer", "rec709", "--input-primaries", "rec709",
            "--dynamic-metadata", "off", *flags])
    part.replace(out)
    return out


def measure(a, r: dict, v: str) -> dict:
    from rudra.qa.hdr_qa import Encoding, QaMeter, load_config
    sys.path.insert(0, str(REPO / "tools" / "b0"))
    import master
    h, w = cv2.imread(r["sdr_frames"][0], cv2.IMREAD_UNCHANGED).shape[:2]
    nits = master.decode_master(a.out / f"{name_of(r)}.{v}.mkv", w, h)
    meter = QaMeter(Encoding("rec2020", 1.0, "display"), load_config(None), None)
    for i, p in enumerate(r["sdr_frames"]):
        codes = cv2.cvtColor(cv2.imread(p, cv2.IMREAD_UNCHANGED)[..., :3], cv2.COLOR_BGR2RGB)
        meter.add(nits[i].astype(np.float32), frame_number=i, source_codes=codes)
    rep = meter.report()
    spf = rep["measured"]["temporal"]["still_pixel_flicker"]
    return {"clip": name_of(r), "look": r["_look"], "variant": v,
            "p95": {b: spf[b]["p95"] for b in BANDS}, "pixels": {b: spf[b]["pixels"] for b in BANDS},
            "verdict": master.band_verdicts(rep)}


def cmd_run(a) -> int:
    from concurrent.futures import ThreadPoolExecutor
    a.out.mkdir(parents=True, exist_ok=True)
    clips = pick(a.manifest, a.split)
    print(f"{len(clips)} {a.split} clips with looks {', '.join(LOOKS)}; {len(VARIANTS)} variants", flush=True)
    for r in clips:
        sdr_movie(a.out, r)
    jobs = [(r, v) for r in clips for v in VARIANTS]
    with ThreadPoolExecutor(max_workers=a.jobs) as pool:
        for n, _ in enumerate(pool.map(lambda rv: render(a, *rv), jobs)):
            if (n + 1) % 20 == 0 or n + 1 == len(jobs):
                print(f"rendered {n + 1}/{len(jobs)}", flush=True)
    done = set()
    log_path = a.out / "shadow_diagnose.jsonl"
    if log_path.exists():
        done = {(x["clip"], x["variant"]) for x in map(json.loads, log_path.read_text(encoding="utf-8").splitlines()) if x}
    with open(log_path, "a", encoding="utf-8") as log:
        for n, (r, v) in enumerate(jobs):
            if (name_of(r), v) in done:
                continue
            log.write(json.dumps(measure(a, r, v)) + "\n")
            log.flush()
            if (n + 1) % 20 == 0 or n + 1 == len(jobs):
                print(f"measured {n + 1}/{len(jobs)}", flush=True)
    return cmd_report(a)


def summarise(rows: list[dict]) -> dict:
    by = {}
    for x in rows:
        by.setdefault(x["clip"], {})[x["variant"]] = x
    out = {"variants": {}, "tail": []}
    for v in VARIANTS:
        vals = {b: [c[v]["p95"][b] for c in by.values() if v in c and c[v]["verdict"][b] in ("PASS", "REVIEW", "FAIL")]
                for b in BANDS}
        out["variants"][v] = {b: {"median": float(np.median(x)) if x else None, "p90": float(np.quantile(x, 0.9)) if x else None,
                                  "fail": sum(1 for c in by.values() if v in c and c[v]["verdict"][b] == "FAIL"),
                                  "measured": len(x)} for b, x in vals.items()}
    # the tail: clips whose shipped master fails the shadow band, and what each variant does to them
    for clip, c in sorted(by.items()):
        s = c.get("shipped")
        if s and s["verdict"]["shadows"] == "FAIL":
            out["tail"].append({"clip": clip, "look": s["look"], "pixels": s["pixels"]["shadows"],
                                **{v: c[v]["p95"]["shadows"] for v in VARIANTS if v in c}})
    return out


def cmd_report(a) -> int:
    rows = [json.loads(l) for l in (a.out / "shadow_diagnose.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
    s = summarise(rows)
    (a.out / "shadow_diagnose_summary.json").write_text(json.dumps(s, indent=1) + "\n", encoding="utf-8")
    print("\nmedian / p90 of each clip's shadow p95 (stops), measured clips only; FAIL count")
    for v, d in s["variants"].items():
        sh = d["shadows"]
        print(f"{v:10s} shadows {sh['median'] if sh['median'] is not None else float('nan'):.3f} / "
              f"{sh['p90'] if sh['p90'] is not None else float('nan'):.3f}  FAIL {sh['fail']:2d} of {sh['measured']:2d}   "
              f"midtones FAIL {d['midtones']['fail']}  clipped FAIL {d['clipped']['fail']}")
    print(f"\nclips whose shipped master FAILs the shadow band: {len(s['tail'])}")
    for t in s["tail"]:
        print(f"  {t['clip']} ({t['look']}, {t['pixels']} px): " + "  ".join(f"{v} {t.get(v, float('nan')):.3f}" for v in VARIANTS))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("run", "report"))
    ap.add_argument("--manifest", type=Path)
    ap.add_argument("--split", default="val")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--jobs", type=int, default=6)
    a = ap.parse_args(argv)
    if a.cmd == "run" and not a.manifest:
        ap.error("run needs --manifest")
    return cmd_run(a) if a.cmd == "run" else cmd_report(a)


if __name__ == "__main__":
    sys.exit(main())
