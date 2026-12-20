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
SECONDS = 5.0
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


def prepare(a) -> int:
    a.out.mkdir(parents=True, exist_ok=True)
    for start in STARTS:
        for size, scale in SIZES.items():
            dst = a.out / f"m{int(start):03d}_{size}.sdr.mkv"
            if dst.exists():
                continue
            vf = ["-vf", f"scale={scale}:flags=lanczos:in_range=tv:out_range=tv"] if scale else []
            part = dst.with_suffix(".part.mkv")
            subprocess.run(["ffmpeg", "-v", "error", "-y", "-ss", str(start), "-i", str(a.source), "-t", str(SECONDS),
                            "-an", *vf, "-c:v", "ffv1", "-pix_fmt", "yuv420p", "-color_primaries", "bt709",
                            "-color_trc", "bt709", "-colorspace", "bt709", "-color_range", "tv", str(part)],
                           check=True, env=b0.cli_env())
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
    row = {"key": key, "arm": arm, "wall_s": round(wall, 2), "bytes": movie.stat().st_size,
           "peak_rss_mb": None if box[0] is None else round(box[0] / 2**20, 1)}
    info.write_text(json.dumps(row) + "\n", encoding="utf-8")
    return row


def render(a) -> int:
    from concurrent.futures import ThreadPoolExecutor, as_completed
    jobs = [(k, s, arm) for k, s in sources(a.out) for arm in ARMS]
    with ThreadPoolExecutor(max_workers=a.jobs) as pool:
        futs = [pool.submit(render_one, a.cli, k, s, arm, a.out) for k, s, arm in jobs]
        for n, fu in enumerate(as_completed(futs)):
            r = fu.result()
            print(f"[{n + 1}/{len(jobs)}] {r['key']} {r['arm']} {r['wall_s']} s", flush=True)
    return 0


def probe(path: Path) -> dict:
    j = json.loads(subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_streams", "-show_entries",
                                   "packet=pts_time,size", "-of", "json", str(path)],
                                  capture_output=True, check=True, text=True, env=b0.cli_env()).stdout)
    s = j["streams"][0]
    return {"width": s["width"], "height": s["height"], "codec": s["codec_name"], "profile": s.get("profile"),
            "level": s.get("level"), "pix_fmt": s.get("pix_fmt"), "transfer": s.get("color_transfer"),
            "primaries": s.get("color_primaries"), "matrix": s.get("color_space"), "range": s.get("color_range"),
            "rate": s.get("r_frame_rate"), "packets": [(float(p["pts_time"]), int(p["size"])) for p in j["packets"]]}


def bitrate(packets: list) -> dict:
    t = np.array(sorted(p[0] for p in packets))
    size = np.array([p[1] for p in sorted(packets)], dtype=np.float64)
    span = max(t[-1] - t[0], 1e-9) + (t[1] - t[0] if len(t) > 1 else 0)
    windows = [size[(t >= x) & (t < x + 1.0)].sum() * 8 / 1e6 for x in t if x + 1.0 <= t[-1] + 1e-6] or [size.sum() * 8 / 1e6 / span]
    return {"mean_mbps": round(size.sum() * 8 / 1e6 / span, 3), "peak_1s_mbps": round(max(windows), 3)}


def frames(path: Path, w: int, h: int, scale: str | None = None):
    vf = ["-vf", scale] if scale else []
    p = subprocess.Popen(["ffmpeg", "-v", "error", "-xerror", "-i", str(path), *vf, "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"],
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


def to_nits(code: np.ndarray, kind: str) -> np.ndarray:
    x = code.astype(np.float64) / 65535.0
    if kind == "hlg":
        from rudra.delivery.profiles import hlg_eotf
        rgb = hlg_eotf(x, 1000)
    else:
        rgb = b0.pq_to_nits(x)
    return rgb @ W2020


def score_one(out: Path, key: str, arm: str) -> dict:
    movie, master = out / f"{key}.{arm}.mp4", out / f"{key}.master.mkv"
    info = probe(movie)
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
    p95 = None
    if pairs:
        k = int(np.searchsorted(np.cumsum(hist), 0.95 * pairs))
        p95 = round((k + 1) * 0.001, 3)
    run = json.loads((out / f"{key}.{arm}.run.json").read_text(encoding="utf-8"))
    rate = bitrate(info.pop("packets"))
    level = (info["level"] or 0) / 30.0
    budget = HIGH_TIER.get(round(level, 1))
    measured = pairs >= SUPPORT
    return {"key": key, "arm": arm, "frames": n, "pairs": pairs, "p95": p95,
            "flicker": "NOT_MEASURED" if not measured else ("PASS" if p95 <= LIMIT else "FAIL"),
            "level": round(level, 1), "high_tier_budget_mbps": budget, **rate,
            "within_level": bool(budget is not None and rate["peak_1s_mbps"] <= budget),
            "fps_export": round(n / run["wall_s"], 3), **run, **{k: v for k, v in info.items() if k != "level"}}


def score(a) -> int:
    from concurrent.futures import ProcessPoolExecutor
    keys = [(k, arm) for k, _ in sources(a.out) for arm in ARMS if arm != "master"]
    with ProcessPoolExecutor(max_workers=a.jobs) as pool, (a.out / "g03_long_scores.jsonl").open("w", encoding="utf-8") as f:
        for row in pool.map(score_one, [a.out] * len(keys), *zip(*keys)):
            f.write(json.dumps(row) + "\n")
            print(row["key"], row["arm"], row["flicker"], row["p95"], f"{row['peak_1s_mbps']} Mb/s", f"L{row['level']}",
                  f"{row['fps_export']} fps", flush=True)
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("prepare", "render", "score"))
    ap.add_argument("--source", type=Path)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--cli", type=Path)
    ap.add_argument("--jobs", type=int, default=2)
    a = ap.parse_args(argv)
    return {"prepare": prepare, "render": render, "score": score}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
