"""G02 dev check of the registered candidates (configs/experiments/g02_temporal_smoothing_1_5.json): temporal_smoothing
0.5 s and 1 s against the shipped 0.25 s, on development data only. Nothing here changes a default.

    .venv\\Scripts\\python.exe tools\\t3\\smoothing_check.py run --manifest G:\\datasets\\corpora\\rudra_1_5_mix2\\moves\\video_manifest_split.jsonl \
        --out G:\\datasets\\t3_smoothing_check --jobs 6
    .venv\\Scripts\\python.exe tools\\t3\\smoothing_check.py report --out G:\\datasets\\t3_smoothing_check

Measures, all on lossless (ffv1rgb16) renders, as registered:
  flicker   still-pixel p95 per band, the QA meter unchanged, every val clip (all looks)
  PU21      -3 / +3 EV against the truth, tools/b0/run.py's scorer and exposure fit unchanged, every val clip
  trails    moving-camera val clips: at pixels whose SDR changes (not clipped, not near black), the p95 of
            |output's log2 change - truth's log2 change| between frames. A constant exposure offset cancels.
  lag       synthetic clips built from the first frame of 6 val scenes: an exposure step of +0.5 and -0.5 stop at
            frame 16, and a +2 stop ramp over frames 16-40. Exposure is applied in linear light to the SDR (BT.1886
            2.4 decode, gain, re-encode, 8-bit). Lag = frames after the change ends until the output's mean log2
            luminance stays within --settle-tol of its settled value (mean of the last 8 frames).
            Dev check 1 (15 Dec) used 48 frames and 0.05 stop, too loose to see the hold; amendment_1 of the
            registration sets 96 frames and 0.01 stop (the defaults now). --synth-only re-runs just these clips.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(REPO), str(REPO / "tools"), str(REPO / "tools" / "b0"), str(REPO / "tools" / "t3")]
import run as b0  # noqa: E402
import shadow_diagnose as sd  # noqa: E402

REG = REPO / "configs" / "experiments" / "g02_temporal_smoothing_1_5.json"
VARIANTS = {"shipped": [], "ts05": ["--temporal-smoothing", "0.5"], "ts1": ["--temporal-smoothing", "1"]}
BANDS = sd.BANDS
W2020 = np.array([0.2627, 0.6780, 0.0593])
W709 = np.array([0.2126, 0.7152, 0.0722])
SYNTH = {"step_up": ("step", 0.5), "step_down": ("step", -0.5), "ramp_up": ("ramp", 2.0)}
N_SYNTH, CHANGE, RAMP_END, SETTLE_TOL = 96, 16, 40, 0.01


# ---- pure helpers (tested in tests/test_t3_smoothing_check.py) ----

def exposure_gains(kind: str, stops: float, n: int = N_SYNTH) -> np.ndarray:
    g = np.zeros(n)
    if kind == "step":
        g[CHANGE:] = stops
    else:
        g[CHANGE:RAMP_END] = np.linspace(0, stops, RAMP_END - CHANGE + 1)[1:]
        g[RAMP_END:] = stops
    return g


def apply_exposure(codes8: np.ndarray, stops: float) -> np.ndarray:
    lin = (codes8.astype(np.float64) / 255.0) ** 2.4 * (2.0 ** stops)
    return np.clip(np.round(np.clip(lin, 0, 1) ** (1 / 2.4) * 255.0), 0, 255).astype(np.uint8)


def change_end(kind: str) -> int:
    return CHANGE if kind == "step" else RAMP_END


def settle_lag(series: np.ndarray, end: int, tol: float = SETTLE_TOL) -> int:
    """Frames after `end` until the series stays within tol of its settled value (mean of the last 8 frames)."""
    settled = float(np.mean(series[-8:]))
    off = np.abs(series - settled) > tol
    late = np.nonzero(off[end:])[0]
    return 0 if late.size == 0 else int(late[-1] + 1)


def mean_log_lum(nits_frame: np.ndarray) -> float:
    return float(np.mean(np.log2(np.maximum(nits_frame @ W2020, 1e-4))))


def trail_p95(out_rel: list, truth_rel: list, sdr: list) -> float | None:
    """p95 of |d log2 out - d log2 truth| at moving, unclipped, not-near-black pixels between consecutive frames."""
    d = []
    for i in range(1, len(sdr)):
        a, b = sdr[i - 1].astype(np.int16), sdr[i].astype(np.int16)
        m = (np.abs(a - b).max(-1) > 2) & (sdr[i].max(-1) < 250) & (sdr[i - 1].max(-1) < 250)
        yt0, yt1 = truth_rel[i - 1] @ W709, truth_rel[i] @ W709
        m &= (yt0 > 0.01) & (yt1 > 0.01)
        if m.sum() < 50:
            continue
        lo = np.log2(np.maximum(out_rel[i] @ W2020, 1e-4)) - np.log2(np.maximum(out_rel[i - 1] @ W2020, 1e-4))
        lt = np.log2(yt1) - np.log2(yt0)
        d.append(np.abs(lo - lt)[m])
    return float(np.quantile(np.concatenate(d), 0.95)) if d else None


def verdict(summary: dict) -> dict:
    """The registered pass rule, candidate by candidate against shipped."""
    s = summary["variants"]["shipped"]
    out = {}
    for v, c in summary["variants"].items():
        if v == "shipped":
            continue
        checks = {
            "shadow_median_lower": c["flicker"]["shadows"]["median"] < s["flicker"]["shadows"]["median"],
            "shadow_p90_lower": c["flicker"]["shadows"]["p90"] < s["flicker"]["shadows"]["p90"],
            "no_band_more_fails": all(c["flicker"][b]["fail"] <= s["flicker"][b]["fail"] for b in BANDS),
            "pu_m3_within_0.1": c["pu_-3ev"] >= s["pu_-3ev"] - 0.1,
            "pu_p3_within_0.1": c["pu_+3ev"] >= s["pu_+3ev"] - 0.1,
            "lag_within_2_frames": all(c["lag"][k] - s["lag"][k] <= 2 for k in c["lag"]),
            "trail_within_0.02": c["trail_median"] <= s["trail_median"] + 0.02,
        }
        out[v] = {"pass": all(checks.values()), "checks": checks}
    return out


# ---- running ----

def synth_clips(a, val: list) -> list:
    """Six val scenes (first one of each look in turn), each as three 48-frame exposure clips."""
    picks, seen = [], set()
    for r in val:
        if r["_look"] not in seen:
            seen.add(r["_look"])
            picks.append(r)
        if len(picks) >= 6:
            break
    out, n = [], a.synth_frames
    for r in picks:
        base = cv2.imread(r["sdr_frames"][0], cv2.IMREAD_UNCHANGED)[..., :3]
        for key, (kind, stops) in SYNTH.items():
            d = a.out / "synth" / f"{sd.name_of(r)}_{key}" if n == 48 else a.out / f"synth{n}" / f"{sd.name_of(r)}_{key}"
            d.mkdir(parents=True, exist_ok=True)
            frames = []
            for i, g in enumerate(exposure_gains(kind, stops, n)):
                p = d / f"f_{i:05d}.png"
                if not p.exists():
                    cv2.imwrite(str(p), apply_exposure(base, g))
                frames.append(str(p))
            out.append({"clip_id": f"synth:{sd.name_of(r)}:{key}" if n == 48 else f"synth{n}:{sd.name_of(r)}:{key}",
                        "sdr_frames": frames, "_look": r["_look"], "_kind": kind, "_key": key, "_n": n})
    return out


def render(a, r: dict, v: str) -> Path:
    out = a.out / f"{sd.name_of(r)}.{v}.mkv"
    if out.exists():
        return out
    part = out.with_name(out.stem + ".part.mkv")
    b0.run([str(b0.CLI), "video", "-", str(sd.sdr_movie(a.out, r)), "--output", str(part), "--format", "ffv1rgb16",
            "--grade", str(b0.GRADE), "--input-transfer", "rec709", "--input-primaries", "rec709",
            "--dynamic-metadata", "off", *VARIANTS[v]])
    part.replace(out)
    return out


def measure_real(a, r: dict, v: str, storage) -> dict:
    import step9_baselines as b9
    import step10_baselines as s10
    import master
    from pipeline import hdr_io
    from rudra.qa.hdr_qa import Encoding, QaMeter, load_config
    h, w = cv2.imread(r["sdr_frames"][0], cv2.IMREAD_UNCHANGED).shape[:2]
    nits = master.decode_master(a.out / f"{sd.name_of(r)}.{v}.mkv", w, h)
    meter = QaMeter(Encoding("rec2020", 1.0, "display"), load_config(None), None)
    sdr, truth_rel, out_rel, pus = [], [], [], []
    for i, (sp, tp) in enumerate(zip(r["sdr_frames"], r["hdr_frames"])):
        codes8 = cv2.cvtColor(cv2.imread(sp, cv2.IMREAD_UNCHANGED)[..., :3], cv2.COLOR_BGR2RGB)
        truth = hdr_io.decode_hdr_u16(cv2.cvtColor(cv2.imread(tp, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB), storage)
        pred = nits[i] / storage.diffuse_white_nits
        codes = codes8.astype(np.float64) / 255.0
        py, ty = pred @ b9.W2020, (truth.astype(np.float64) @ s10.M709_2020.T.astype(np.float64)) @ b9.W2020
        k = s10.fit(py, ty, codes.max(-1))
        if k is not None:
            pus.append(b9.score(py * k, ty, codes.max(-1)))
        meter.add(nits[i].astype(np.float32), frame_number=i, source_codes=codes8)
        sdr.append(codes8)
        truth_rel.append(truth.astype(np.float64))
        out_rel.append(pred)
    rep = meter.report()
    spf = rep["measured"]["temporal"]["still_pixel_flicker"]
    return {"kind": "real", "clip": sd.name_of(r), "look": r["_look"], "variant": v,
            "p95": {b: spf[b]["p95"] for b in BANDS}, "verdict": master.band_verdicts(rep),
            "pu_-3ev": float(np.mean([p["pu_-3ev"] for p in pus])) if pus else None,
            "pu_+3ev": float(np.mean([p["pu_+3ev"] for p in pus])) if pus else None,
            "trail_p95": trail_p95(out_rel, truth_rel, sdr)}


def measure_synth(a, r: dict, v: str) -> dict:
    import master
    h, w = cv2.imread(r["sdr_frames"][0], cv2.IMREAD_UNCHANGED).shape[:2]
    nits = master.decode_master(a.out / f"{sd.name_of(r)}.{v}.mkv", w, h)
    series = np.array([mean_log_lum(f) for f in nits])
    return {"kind": "synth", "clip": sd.name_of(r), "key": r["_key"], "variant": v, "n": r["_n"], "tol": a.settle_tol,
            "lag": settle_lag(series, change_end(r["_kind"]), a.settle_tol), "series": [round(float(x), 4) for x in series]}


def cmd_run(a) -> int:
    from concurrent.futures import ThreadPoolExecutor
    from pipeline import hdr_io
    a.out.mkdir(parents=True, exist_ok=True)
    storage = hdr_io.HDRStorage.from_dict(json.loads((a.manifest.parent / "_ingest_config.json").read_text(encoding="utf-8"))["storage"])
    val = sd.pick(a.manifest, a.split, looks=("aces1", "aces2", "agx", "bt2390", "camera_log", "clip", "hable", "reinhard"))
    syn = synth_clips(a, val)
    print(f"{len(val)} {a.split} clips (all looks) and {len(syn)} synthetic exposure clips; variants {', '.join(VARIANTS)}", flush=True)
    for r in (syn if a.synth_only else val + syn):
        sd.sdr_movie(a.out, r)
    jobs = [(r, v) for r in (syn if a.synth_only else val + syn) for v in VARIANTS]
    with ThreadPoolExecutor(max_workers=a.jobs) as pool:
        for n, _ in enumerate(pool.map(lambda rv: render(a, *rv), jobs)):
            if (n + 1) % 30 == 0 or n + 1 == len(jobs):
                print(f"rendered {n + 1}/{len(jobs)}", flush=True)
    log_path = a.out / "smoothing_check.jsonl"
    done = set()
    if log_path.exists():
        done = {(x["clip"], x["variant"]) for x in map(json.loads, filter(str.strip, log_path.read_text(encoding="utf-8").splitlines()))}
    with open(log_path, "a", encoding="utf-8") as log:
        for n, (r, v) in enumerate(jobs):
            if (sd.name_of(r), v) in done:
                continue
            row = measure_synth(a, r, v) if "_kind" in r else measure_real(a, r, v, storage)
            log.write(json.dumps(row) + "\n")
            log.flush()
            if (n + 1) % 30 == 0 or n + 1 == len(jobs):
                print(f"measured {n + 1}/{len(jobs)}", flush=True)
    return cmd_report(a)


def lag_gaps(rows: list, n: int) -> dict:
    """Each setting's level gap to shipped (stops, mean over clips) at 4, 8 and 12 frames after the change ends."""
    by = {}
    for x in rows:
        if x["kind"] == "synth" and x.get("n", 48) == n:
            by.setdefault((x["clip"].split(".")[0], x["key"]), {})[x["variant"]] = np.array(x["series"])
    out = {}
    for v in VARIANTS:
        for k in SYNTH:
            end = change_end(SYNTH[k][0])
            g = {}
            for d in (4, 8, 12):
                vals = [abs(s[v][end + d] - s["shipped"][end + d]) for (c, kk), s in by.items()
                        if kk == k and v in s and "shipped" in s and end + d < len(s[v])]
                g[f"+{d}"] = float(np.mean(vals)) if vals else None
            out.setdefault(v, {})[k] = g
    return out


def summarise(rows: list, n: int = N_SYNTH) -> dict:
    out = {"variants": {}, "synth_frames": n, "lag_gap_to_shipped": lag_gaps(rows, n)}
    for v in VARIANTS:
        real = [x for x in rows if x["kind"] == "real" and x["variant"] == v]
        syn = [x for x in rows if x["kind"] == "synth" and x["variant"] == v and x.get("n", 48) == n]
        fl = {}
        for b in BANDS:
            vals = [x["p95"][b] for x in real if x["verdict"][b] in ("PASS", "REVIEW", "FAIL")]
            fl[b] = {"median": float(np.median(vals)) if vals else float("nan"),
                     "p90": float(np.quantile(vals, 0.9)) if vals else float("nan"),
                     "fail": sum(1 for x in real if x["verdict"][b] == "FAIL"), "measured": len(vals)}
        pm3 = [x["pu_-3ev"] for x in real if x["pu_-3ev"] is not None]
        pp3 = [x["pu_+3ev"] for x in real if x["pu_+3ev"] is not None]
        tr = [x["trail_p95"] for x in real if x["trail_p95"] is not None]
        out["variants"][v] = {
            "clips": len(real), "flicker": fl,
            "pu_-3ev": float(np.mean(pm3)) if pm3 else float("nan"), "pu_+3ev": float(np.mean(pp3)) if pp3 else float("nan"),
            "trail_median": float(np.median(tr)) if tr else float("nan"), "trail_clips": len(tr),
            "lag": {f"{x['clip']}": x["lag"] for x in syn},
            "lag_by_kind": {k: float(np.mean([x["lag"] for x in syn if x["key"] == k])) if any(x["key"] == k for x in syn) else None
                            for k in SYNTH},
        }
    out["verdict"] = verdict(out)
    return out


def cmd_report(a) -> int:
    rows = [json.loads(l) for l in (a.out / "smoothing_check.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
    s = summarise(rows, a.synth_frames)
    (a.out / ("smoothing_check_summary.json" if a.synth_frames == 48 else f"smoothing_check_summary_{a.synth_frames}.json")).write_text(json.dumps(s, indent=1) + "\n", encoding="utf-8")
    print("\nvariant   shadows med/p90  FAIL sh/mid/hi/clip   PU21 -3/+3     trail p95   lag step+/step-/ramp (frames, mean)")
    for v, d in s["variants"].items():
        f = d["flicker"]
        lk = d["lag_by_kind"]
        print(f"{v:8s}  {f['shadows']['median']:.3f}/{f['shadows']['p90']:.3f}    "
              f"{f['shadows']['fail']}/{f['midtones']['fail']}/{f['highlights']['fail']}/{f['clipped']['fail']}"
              f"            {d['pu_-3ev']:.2f}/{d['pu_+3ev']:.2f}    {d['trail_median']:.4f}      "
              + "/".join(f"{lk[k]:.1f}" if lk[k] is not None else "n/a" for k in SYNTH))
    print(f"\nlag on {a.synth_frames}-frame synthetic clips, tolerance {a.settle_tol} stop; level gap to shipped at +4/+8/+12 frames after the change ends (stops, mean):")
    for v, g in s["lag_gap_to_shipped"].items():
        if v != "shipped":
            print(f"  {v:6s} " + "   ".join(f"{k} " + "/".join(f"{g[k][d]:.3f}" if g[k][d] is not None else "n/a" for d in ("+4", "+8", "+12")) for k in SYNTH))
    print("\nregistered verdict (configs/experiments/g02_temporal_smoothing_1_5.json):")
    for v, x in s["verdict"].items():
        failed = [k for k, ok in x["checks"].items() if not ok]
        print(f"  {v}: {'PASS' if x['pass'] else 'FAIL'}" + (f"  (failed: {', '.join(failed)})" if failed else ""))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("run", "report"))
    ap.add_argument("--manifest", type=Path)
    ap.add_argument("--split", default="val")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--jobs", type=int, default=6)
    ap.add_argument("--synth-frames", type=int, default=N_SYNTH)
    ap.add_argument("--settle-tol", type=float, default=SETTLE_TOL)
    ap.add_argument("--synth-only", action="store_true", help="render and measure only the synthetic exposure clips")
    a = ap.parse_args(argv)
    if a.cmd == "run" and not a.manifest:
        ap.error("run needs --manifest")
    return cmd_run(a) if a.cmd == "run" else cmd_report(a)


if __name__ == "__main__":
    sys.exit(main())
