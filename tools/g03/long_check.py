"""G03 long-form export check (RC1, 19 Dec 2026; registration configs/experiments/g03_long_check_1_5.json).

Real, already-compressed camera footage (Netflix Open Content Meridian, the SDR UHD 59.94p H.264 encode, CC BY 4.0),
long excerpts at UHD and HD, rendered by the CLI once as the lossless master and once per delivery arm. The encode's
own flicker is measured against that master, frame by frame (streamed, so UHD fits in memory), as the 15 Dec G03
studies measured it: at pixels whose master level is 0.05-10 nits in both frames and moves by at most 0.01 stop, the
p95 of the delivered frame's absolute change (log2, 0.005-nit floor); at least 1000 pairs. Also: bitrate per second,
signalled profile/level/tier, frame count, a full decode with -xerror, wall time and peak memory of each export.

    python tools/g03/long_check.py prepare --source <Meridian.mp4> --out <dir>
    python tools/g03/long_check.py render  --out <dir> --cli <rudra-native> [--jobs 2]
    python tools/g03/long_check.py score   --out <dir> [--jobs 2]
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
import threading
import time
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(REPO), str(REPO / "tools" / "b0")]
import run as b0  # noqa: E402  (cli_env, pq_to_nits, GRADE)

REG = REPO / "configs" / "experiments" / "g03_long_check_1_5.json"
STARTS = (60.0, 330.0, 480.0)      # seconds into Meridian (amendment 1: 330 replaces 240, used to test this tool)
FRAME_COUNT = 300
RATE_NUM, RATE_DEN = 60000, 1001
SIZES = {"uhd": None, "hd": "1920:1080"}
ARMS = {"master": ["--format", "ffv1rgb16"],
        "hdr10": ["--format", "hdr10"], "hdr10_qp1": ["--format", "hdr10", "--hevc-quality", "qp1"],
        "hlg": ["--format", "hlg"], "hlg_qp1": ["--format", "hlg", "--hevc-quality", "qp1"]}
INPUT = ["--input-transfer", "rec709", "--input-primaries", "rec709", "--input-matrix", "bt709", "--input-range", "limited"]
W2020 = np.array([0.2627, 0.6780, 0.0593])
LOW, HIGH, STILL, FLOOR, LIMIT, SUPPORT = 0.05, 10.0, 0.01, 0.005, 0.10, 1000
# HEVC Main 10 High tier maximum bitrate (Mbit/s) by level, Rec. ITU-T H.265 Table A.8.
HIGH_TIER = {4.1: 50, 5.0: 100, 5.1: 160, 5.2: 240, 6.0: 240, 6.1: 480, 6.2: 800}


def sources(out: Path) -> list[tuple[str, Path]]:
    return [(f"m{int(s):03d}_{size}", out / f"m{int(s):03d}_{size}.sdr.mkv") for s in STARTS for size in SIZES]


def validate_excerpt(path: Path, size: str) -> None:
    info = probe(path)
    expected = (3840, 2160) if size == "uhd" else (1920, 1080)
    tags = tuple(info[k] for k in ("codec", "pix_fmt", "primaries", "transfer", "matrix", "range"))
    if (info["width"], info["height"]) != expected or tags != ("ffv1", "yuv420p", "bt709", "bt709", "bt709", "tv"):
        raise ValueError(f"Unexpected G03 source format: {path}")
    pts = [p[0] for p in info["packets"]]
    # Matroska rounds each presentation time to a millisecond.
    if len(pts) != FRAME_COUNT or not all(abs(t - i*RATE_DEN/RATE_NUM) <= .000501 for i, t in enumerate(pts)):
        raise ValueError(f"{path}: expected 300 consecutive frames at 60000/1001 from zero. "
                         "Preserve old results and prepare in a fresh directory.")


def prepare(a) -> int:
    a.out.mkdir(parents=True, exist_ok=True)
    for start in STARTS:
        for size, scale in SIZES.items():
            dst = a.out / f"m{int(start):03d}_{size}.sdr.mkv"
            if dst.exists():
                validate_excerpt(dst, size)
                continue
            vf = "setparams=range=limited:color_primaries=bt709:color_trc=bt709:colorspace=bt709,setpts=PTS-STARTPTS"
            if scale:
                vf += f",scale={scale}:flags=lanczos:in_range=tv:out_range=tv"
            part = dst.with_suffix(".part.mkv")
            subprocess.run(["ffmpeg", "-v", "error", "-xerror", "-y", "-ss", str(start), "-i", str(a.source),
                            "-map", "0:v:0", "-frames:v", str(FRAME_COUNT), "-an", "-vf", vf,
                            "-fps_mode", "passthrough", "-c:v", "ffv1", "-pix_fmt", "yuv420p", "-color_primaries", "bt709",
                            "-color_trc", "bt709", "-colorspace", "bt709", "-color_range", "tv", str(part)],
                           check=True, env=b0.cli_env())
            validate_excerpt(part, size)
            part.replace(dst)
            print(dst.name, flush=True)
    return 0


def peak_memory(pid: int, stop: threading.Event, box: list) -> None:
    try:
        import psutil
        p = psutil.Process(pid)
        while not stop.is_set():
            try:
                rss = p.memory_info().rss + sum(c.memory_info().rss for c in p.children(recursive=True))
                box[0] = max(box[0], rss)
            except psutil.Error:
                pass
            time.sleep(0.5)
    except Exception:   # psutil missing: memory is not reported
        box[0] = None


def render_one(cli: Path, key: str, src: Path, arm: str, out: Path) -> dict:
    ext = "mkv" if arm == "master" else "mp4"
    movie, info = out / f"{key}.{arm}.{ext}", out / f"{key}.{arm}.run.json"
    if movie.exists() and info.exists():
        validate_native(movie, key, arm)
        return json.loads(info.read_text(encoding="utf-8"))
    part = out / f"{key}.{arm}.part.{ext}"
    t0 = time.perf_counter()
    p = subprocess.Popen([str(cli), "video", "-", str(src), "--output", str(part), "--grade", str(b0.GRADE), *INPUT,
                          *ARMS[arm]], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=b0.cli_env())
    stop, box = threading.Event(), [0]
    watch = threading.Thread(target=peak_memory, args=(p.pid, stop, box), daemon=True)
    watch.start()
    so, se = p.communicate()
    stop.set()
    watch.join()
    if p.returncode != 0:
        raise RuntimeError(f"{key} {arm}: exit {p.returncode}: {se.strip()[-500:]}")
    wall = time.perf_counter() - t0
    part.replace(movie)
    report = Path(str(part) + ".json")
    if report.exists():
        report.replace(Path(str(movie) + ".json"))
    validate_native(movie, key, arm)
    row = {"key": key, "arm": arm, "wall_s": round(wall, 2), "bytes": movie.stat().st_size,
           "peak_rss_mb": None if box[0] is None else round(box[0] / 2**20, 1)}
    info.write_text(json.dumps(row) + "\n", encoding="utf-8")
    return row


STANDARD_ARMS = ("master", "hdr10", "hlg")


def render(a) -> int:
    from concurrent.futures import ThreadPoolExecutor, as_completed
    for key, path in sources(a.out):
        validate_excerpt(path, key.split("_")[-1])
    jobs = [(k, s, arm) for k, s in sources(a.out) for arm in (STANDARD_ARMS if a.standard else ARMS)]
    with ThreadPoolExecutor(max_workers=a.jobs) as pool:
        futs = [pool.submit(render_one, a.cli, k, s, arm, a.out) for k, s, arm in jobs]
        for n, fu in enumerate(as_completed(futs)):
            r = fu.result()
            print(f"[{n + 1}/{len(jobs)}] {r['key']} {r['arm']} {r['wall_s']} s", flush=True)
    return 0


def hevc_tier(extradata: str) -> str:
    # The hvcC record starts with version 1, followed by profile space (2 bits),
    # general_tier_flag (1 bit) and general_profile_idc (5 bits).
    first = extradata.strip().splitlines()
    if not first or not first[0].startswith("00000000: "):
        raise ValueError("Missing HEVC decoder configuration")
    header = bytes.fromhex(first[0][10:14])
    if len(header) != 2 or header[0] != 1:
        raise ValueError("Expected an MP4 HEVC decoder configuration record")
    return "High" if header[1] & 0x20 else "Main"


def probe(path: Path) -> dict:
    # Only MP4 needs the hvcC record. Avoid formatting multi-GB FFV1 packet payloads.
    extra = ["-show_data"] if path.suffix.lower() == ".mp4" else []
    j = json.loads(subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_streams", *extra, "-show_entries",
                                   "packet=pts_time,size", "-of", "json", str(path)],
                                  capture_output=True, check=True, text=True, env=b0.cli_env()).stdout)
    s = j["streams"][0]
    tier = hevc_tier(s.get("extradata", "")) if s["codec_name"] == "hevc" and path.suffix.lower() == ".mp4" else None
    return {"tier": tier, "width": s["width"], "height": s["height"], "codec": s["codec_name"], "profile": s.get("profile"),
            "level": s.get("level"), "pix_fmt": s.get("pix_fmt"), "transfer": s.get("color_transfer"),
            "primaries": s.get("color_primaries"), "matrix": s.get("color_space"), "range": s.get("color_range"),
            "rate": s.get("r_frame_rate"), "packets": [(float(p["pts_time"]), int(p["size"])) for p in j["packets"]]}


def bitrate(packets: list) -> dict:
    t = np.array(sorted(p[0] for p in packets))
    size = np.array([p[1] for p in sorted(packets)], dtype=np.float64)
    span = max(t[-1] - t[0], 1e-9) + (t[1] - t[0] if len(t) > 1 else 0)
    # Include the last packet. Its timestamp marks the start of the final frame.
    windows = [size[(t >= x) & (t < x + 1.0)].sum() * 8 / 1e6 for x in t] if span >= 1 else [size.sum() * 8 / 1e6 / span]
    return {"mean_mbps": round(size.sum() * 8 / 1e6 / span, 3), "peak_1s_mbps": round(max(windows), 3)}


def frames(path: Path, w: int, h: int, scale: str | None = None):
    vf = ["-vf", scale] if scale else []
    p = subprocess.Popen(["ffmpeg", "-v", "error", "-xerror", "-i", str(path), *vf, "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"],
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=b0.cli_env())
    n = w * h * 3 * 2
    while True:
        buf = p.stdout.read(n)
        if len(buf) < n:
            break
        yield np.frombuffer(buf, "<u2").reshape(h, w, 3)
    err = p.stderr.read().decode(errors="replace")
    if p.wait() != 0 or len(buf) not in (0,):
        raise RuntimeError(f"decode {path.name}: {err.strip()[-300:] or 'short frame'}")


PQ_TABLE = b0.pq_to_nits(np.arange(65536, dtype=np.float64)/65535.)


def to_nits(code: np.ndarray, kind: str) -> np.ndarray:
    if kind == "hlg":
        x = code.astype(np.float64) / 65535.0
        from rudra.delivery.profiles import hlg_eotf
        rgb = hlg_eotf(x, 1000)
    else:
        rgb = PQ_TABLE[code]
    return rgb @ W2020


def validate_delivery(info: dict, key: str, arm: str) -> None:
    expected = (1920, 1080) if key.endswith("_hd") else (3840, 2160)
    transfer = "arib-std-b67" if arm.startswith("hlg") else "smpte2084"
    tags = tuple(info[k] for k in ("codec", "profile", "pix_fmt", "transfer", "primaries", "matrix", "range"))
    if (info["width"], info["height"]) != expected or tags != (
            "hevc", "Main 10", "yuv420p10le", transfer, "bt2020", "bt2020nc", "tv"):
        raise ValueError(f"{key} {arm}: unexpected format or tags {tags}")
    pts = sorted(p[0] for p in info["packets"])
    if len(pts) != FRAME_COUNT or not all(abs(t-i*RATE_DEN/RATE_NUM) <= .000501 for i, t in enumerate(pts)):
        raise ValueError(f"{key} {arm}: incorrect frame count or timing")


def validate_native(path: Path, key: str, arm: str) -> None:
    report = json.loads(Path(str(path)+".json").read_text(encoding="utf-8"))
    timing = report["timing"]
    if timing["frames"] != FRAME_COUNT or abs(timing["start"]) > .000501:
        raise ValueError(f"{path}: stale or incomplete native render")
    info = probe(path)
    if arm != "master":
        validate_delivery(info, key, arm)
        return
    pts = [p[0] for p in info["packets"]]
    expected = (1920, 1080) if key.endswith("_hd") else (3840, 2160)
    if ((info["width"], info["height"]) != expected or info["codec"] != "ffv1"
            or info["pix_fmt"] != "gbrp16le" or len(pts) != FRAME_COUNT
            or not all(abs(t-i*RATE_DEN/RATE_NUM) <= .000501 for i, t in enumerate(pts))):
        raise ValueError(f"{path}: unexpected master format or timing")


def score_one(out: Path, key: str, arm: str) -> dict:
    movie, master = out / f"{key}.{arm}.mp4", out / f"{key}.master.mkv"
    validate_native(master, key, "master")
    validate_native(movie, key, arm)
    run = json.loads((out / f"{key}.{arm}.run.json").read_text(encoding="utf-8"))
    return score_files(master, movie, key, arm, run)


def within_delivery_level(key: str, level: float, peak_mbps: float) -> bool:
    """Enforce the panel limit as well as the signalled level's bitrate budget."""
    budget = HIGH_TIER.get(round(level, 1))
    maximum = 4.1 if key.endswith("_hd") else 5.1
    return bool(budget is not None and level <= maximum and peak_mbps <= budget)


def score_files(master: Path, movie: Path, key: str, arm: str, run: dict) -> dict:
    info = probe(movie)
    validate_delivery(info, key, arm)
    w, h = info["width"], info["height"]
    kind = "hlg" if arm.startswith("hlg") else "pq"
    yuv = f"scale=in_color_matrix=bt2020:in_range=tv:out_range=full"
    hist = np.zeros(4000, np.int64)
    pairs = n = 0
    prev = None
    for mc, dc in zip(frames(master, w, h), frames(movie, w, h, yuv), strict=True):
        ym = to_nits(mc, "pq")
        yd = to_nits(dc, kind)
        if prev is not None:
            pm, pd = prev
            ok = (ym >= LOW) & (ym <= HIGH) & (pm >= LOW) & (pm <= HIGH)
            ok[ok] = np.abs(np.log2(ym[ok]) - np.log2(pm[ok])) <= STILL
            d = np.abs(np.log2(np.maximum(yd[ok], FLOOR)) - np.log2(np.maximum(pd[ok], FLOOR)))
            hist += np.histogram(np.minimum(d, 4 - 1e-6), bins=4000, range=(0, 4))[0]
            pairs += int(d.size)
        prev = (ym, yd)
        n += 1
    if n != FRAME_COUNT or len(info["packets"]) != FRAME_COUNT:
        raise ValueError(f"{key} {arm}: expected {FRAME_COUNT} frames")
    p95 = None
    if pairs:
        k = int(np.searchsorted(np.cumsum(hist), 0.95 * pairs))
        p95 = round((k + 1) * 0.001, 3)
    rate = bitrate(info.pop("packets"))
    level = (info["level"] or 0) / 30.0
    budget = HIGH_TIER.get(round(level, 1))
    measured = pairs >= SUPPORT
    return {"key": key, "arm": arm, "frames": n, "pairs": pairs, "p95": p95,
            "flicker": "NOT_MEASURED" if not measured else ("PASS" if p95 <= LIMIT else "FAIL"),
            "level": round(level, 1), "high_tier_budget_mbps": budget, **rate,
            "within_level": within_delivery_level(key, level, rate["peak_1s_mbps"]),
            "fps_export": round(n / run["wall_s"], 3), **run, **{k: v for k, v in info.items() if k != "level"}}


def standard_passed(row: dict, qc: dict) -> bool:
    # Percentiles can be NumPy scalars. Even a failing verdict must be
    # JSON-serializable so the remaining comparisons run.
    return bool(row["frames"] == FRAME_COUNT and row["pairs"] >= SUPPORT
                and row["flicker"] == "PASS" and row["p95"] <= LIMIT and row["within_level"] is True
                and qc.get("passed") is True and qc.get("decoded_without_errors") is True
                and qc.get("video_frames") == FRAME_COUNT)


def score(a) -> int:
    from concurrent.futures import ProcessPoolExecutor
    for key, path in sources(a.out):
        validate_excerpt(path, key.split("_")[-1])
    keys = [(k, arm) for k, _ in sources(a.out) for arm in (STANDARD_ARMS if a.standard else ARMS) if arm != "master"]
    filename = "g03_standard_scores.jsonl" if a.standard else "g03_long_scores.jsonl"
    failed = []
    with ProcessPoolExecutor(max_workers=a.jobs) as pool, (a.out / filename).open("w", encoding="utf-8") as f:
        for row in pool.map(score_one, [a.out] * len(keys), *zip(*keys)):
            if a.standard:
                report = a.out / f"{row['key']}.{row['arm']}.mp4.json"
                qc = json.loads(report.read_text(encoding="utf-8")).get("qc") or {}
                row["standard_passed"] = standard_passed(row, qc)
                if not row["standard_passed"]:
                    failed.append(report.name)
            f.write(json.dumps(row) + "\n")
            print(row["key"], row["arm"], row["flicker"], row["p95"], f"{row['peak_1s_mbps']} Mb/s", f"L{row['level']}",
                  f"{row['fps_export']} fps", flush=True)
    if failed:
        print("Standard delivery failed for", ", ".join(failed), file=sys.stderr)
        return 1
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("prepare", "render", "score"))
    ap.add_argument("--source", type=Path)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--cli", type=Path)
    ap.add_argument("--jobs", type=int, default=2)
    ap.add_argument("--standard", action="store_true",
                    help="Render only the reference master and default HDR10/HLG. Fail scoring on QC, flicker or level errors.")
    a = ap.parse_args(argv)
    return {"prepare": prepare, "render": render, "score": score}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
