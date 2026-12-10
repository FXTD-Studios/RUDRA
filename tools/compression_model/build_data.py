"""Step 25 (1.5): the compression model's pairs, from FXTD Studios camera footage.

Registered: configs/experiments/step25_compression_model_1_5.json (read it before changing anything here).

Each shot of the fxtd_camera records (ARRI ALEXA ProRes LogC3 movies, RED EXR sequences in linear REDWideGamut) is
read at 1920 wide, made into a display SDR (camera gamut -> Rec.709, exposure, a filmic curve, gamma 2.4), written as a
lossless 10-bit 4:2:0 FFV1 master, encoded with x264 or x265 at a drawn CRF and preset, and decoded again. The pair is
(the encode's 8-bit 4:2:0 codes, the master's 10-bit 4:2:0 codes).

Roles, by the records' own scene split (pipeline/assign_splits.py):
  train   training crops: 256 x 256 x F frames, aligned to 16 px (the codec's grid stays aligned)
  select  crops from a few train-split scenes kept out of training: the checkpoint is chosen on them
  test    the val-split scenes, never trained on or chosen on: full-frame masters and the three web encodes the
          compression tests use (x264 CRF 20, x264 CRF 28, x265 CRF 30), scored once by evaluate.py

Names of scenes stay out of the outputs' names: each scene is its hash.

  python tools/compression_model/build_data.py --records G:/datasets/corpora/rudra_1_5_mix2/fxtd_camera \
      --out G:/rudra_training/ccm_1_5b [--workers 6] [--smoke]
"""
from __future__ import annotations

import argparse
import glob
import hashlib
import json
import os
import random
import re
import shutil
import subprocess
import sys
import time
from concurrent.futures import ProcessPoolExecutor, as_completed

import numpy as np

WIDTH = 1920
CROP = 256
TEST_ENCODES = {
    "x264_crf20": ["-c:v", "libx264", "-preset", "medium", "-crf", "20"],
    "x264_crf28": ["-c:v", "libx264", "-preset", "medium", "-crf", "28"],
    "x265_crf30": ["-c:v", "libx265", "-preset", "medium", "-crf", "30", "-x265-params", "log-level=error"],
}
TAGS = ["-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709"]

# ---- colour ---------------------------------------------------------------------------------------------------------

PRIMARIES = {
    "rec709": ((0.640, 0.330), (0.300, 0.600), (0.150, 0.060)),
    "awg3": ((0.6840, 0.3130), (0.2210, 0.8480), (0.0861, -0.1020)),
    "rwg": ((0.780308, 0.304253), (0.121595, 1.493994), (0.095612, -0.084589)),
}
D65 = (0.3127, 0.3290)


def rgb_to_xyz(name: str) -> np.ndarray:
    p = PRIMARIES[name]
    m = np.array([[x / y, 1.0, (1 - x - y) / y] for x, y in p]).T
    w = np.array([D65[0] / D65[1], 1.0, (1 - D65[0] - D65[1]) / D65[1]])
    return m * np.linalg.solve(m, w)


def to_rec709(name: str) -> np.ndarray:
    return np.linalg.solve(rgb_to_xyz("rec709"), rgb_to_xyz(name)).astype(np.float32)


def logc3_to_linear(t: np.ndarray) -> np.ndarray:   # ARRI LogC3, EI 800
    cut, a, b, c, d, e, f = 0.010591, 5.555556, 0.052272, 0.247190, 0.385537, 5.367655, 0.092809
    return np.where(t > e * cut + f, (np.power(10.0, (t - d) / c) - b) / a, (t - f) / e).astype(np.float32)


def filmic(x: np.ndarray) -> np.ndarray:   # a common fit of the ACES 1 curve (Narkowicz 2015), display-linear out
    return np.clip(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0)


def draw_grade(rng: random.Random) -> dict:
    """10 Dec 2026 (amendment_2026_12_10_grade): a colourist's look, drawn per segment, so the pairs carry the saturated,
    tinted colour of graded web video (the smoke run lost 7 dB of chroma on the graded 01V after 100 steps)."""
    return {"wb": [round(rng.uniform(-0.15, 0.15), 3), round(rng.uniform(-0.15, 0.15), 3)],
            "sat": round(rng.uniform(0.8, 1.9), 3), "contrast": round(rng.uniform(0.85, 1.2), 3)}


def display_sdr(lin_cam: np.ndarray, gamut: str, ev: float, grade: dict | None = None) -> np.ndarray:
    """Camera-linear frames (F, H, W, 3) -> display SDR codes 0..1 (Rec.709, gamma 2.4). Exposure from the middle
    frame's median luminance (to 0.18) plus `ev` stops; then the grade, if any: white balance (red and blue gains
    before the curve), saturation around luma and contrast around mid-grey on the display codes."""
    lin = np.maximum(lin_cam @ to_rec709(gamut).T, 0.0)
    mid = lin[len(lin) // 2]
    y = mid @ np.array([0.2126, 0.7152, 0.0722], np.float32)
    y = y[y > 1e-6]
    med = float(np.median(y)) if y.size else 0.18
    gain = float(np.clip(0.18 / max(med, 1e-6), 1 / 64, 64)) * 2.0 ** ev
    if grade:
        lin = lin * np.array([1 + grade["wb"][0], 1.0, 1 + grade["wb"][1]], np.float32)
    d = np.power(filmic(lin * gain), 1 / 2.4).astype(np.float32)
    if grade:
        luma = (d @ np.array([0.2126, 0.7152, 0.0722], np.float32))[..., None]
        d = luma + (d - luma) * np.float32(grade["sat"])
        d = 0.5 + (d - 0.5) * np.float32(grade["contrast"])
        d = np.clip(d, 0.0, 1.0)
    return d.astype(np.float32)

# ---- reading a shot -------------------------------------------------------------------------------------------------


def ffmpeg(args, inp: bytes | None = None, out: bool = False) -> bytes:
    p = subprocess.run(["ffmpeg", "-v", "error", "-nostdin", "-y"] + args, input=inp,
                       stdout=subprocess.PIPE if out else subprocess.DEVNULL, stderr=subprocess.PIPE)
    if p.returncode != 0:
        raise RuntimeError("ffmpeg " + " ".join(args[:6]) + ": " + p.stderr.decode(errors="replace")[-400:])
    return p.stdout


def fps_of(path: str) -> float:
    p = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=r_frame_rate",
                        "-of", "csv=p=0", path], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    try:
        n, d = p.stdout.strip().split("/")
        return float(n) / float(d)
    except Exception:
        return 24.0


def even(v: int) -> int:
    return v - (v % 2)


def read_movie(path: str, start: int, count: int) -> np.ndarray:
    """LogC3 movie frames start..start+count-1 at 1920 wide -> the log signal 0..1, float32 (F, H, W, 3)."""
    fps = fps_of(path)
    vf = f"scale={WIDTH}:-2:flags=lanczos"
    raw = ffmpeg(["-ss", f"{start / fps:.6f}", "-i", path, "-frames:v", str(count), "-vf", vf,
                  "-pix_fmt", "rgb48le", "-f", "rawvideo", "-"], out=True)
    a = np.frombuffer(raw, np.uint16)
    h = a.size // (count * WIDTH * 3)
    if h <= 0:
        raise RuntimeError("no frames")
    n = a.size // (h * WIDTH * 3)
    return (a[: n * h * WIDTH * 3].reshape(n, h, WIDTH, 3).astype(np.float32) / 65535.0)


def read_exr(paths: list[str]) -> np.ndarray:
    """EXR frames (linear RGB) at 1920 wide, float32 (F, H, W, 3). Read with the OpenEXR module (OpenCV 5's wheel has
    no EXR reader)."""
    import cv2
    import OpenEXR
    out = []
    for p in paths:
        with OpenEXR.File(p, separate_channels=True) as f:
            ch = f.channels()
            if not all(k in ch for k in ("R", "G", "B")):
                raise RuntimeError("an EXR frame without R, G and B")
            im = np.stack([np.asarray(ch[k].pixels, np.float32) for k in ("R", "G", "B")], -1)
        h = even(round(im.shape[0] * WIDTH / im.shape[1]))
        out.append(cv2.resize(im, (WIDTH, h), interpolation=cv2.INTER_AREA))
    return np.stack(out)

# ---- the records ----------------------------------------------------------------------------------------------------


def scene_hash(scene_id: str) -> str:
    return hashlib.sha1(scene_id.encode()).hexdigest()[:10]


def load_shots(records_dir: str) -> list[dict]:
    shots: dict[str, dict] = {}
    for f in sorted(glob.glob(os.path.join(records_dir, "_records.*.jsonl"))):
        for line in open(f, encoding="utf-8"):
            r = json.loads(line)
            s = shots.setdefault(r["scene_id"], {"scene": r["scene_id"], "hash": scene_hash(r["scene_id"]),
                                                  "split": r.get("split"), "encoding": r.get("source_encoding"),
                                                  "gamut": r.get("source_gamut"), "paths": set(),
                                                  "frames": int(r.get("shot_frames") or 0)})
            s["paths"].add(r["source_path"])
    out = []
    for s in shots.values():
        paths = sorted(s["paths"])
        if s["encoding"] == "logc3" and s["gamut"] == "awg3" and len(paths) == 1 and paths[0].lower().endswith((".mov", ".mxf")):
            s.update(kind="movie", source=paths[0])
        elif s["encoding"] == "linear" and s["gamut"] == "rwg" and paths[0].lower().endswith(".exr"):
            m = re.match(r"^(.*?)(\d+)\.exr$", os.path.basename(paths[0]), re.I)
            folder = os.path.dirname(paths[0])
            if not m or not os.path.isdir(folder):
                continue
            pat = re.compile(re.escape(m.group(1)) + r"(\d+)\.exr$", re.I)
            nums = sorted((int(pm.group(1)), n) for n in os.listdir(folder) if (pm := pat.match(n)))
            # the longest run of consecutive frame numbers
            best, cur = [], []
            for k, (num, name) in enumerate(nums):
                cur = cur + [(num, name)] if cur and num == cur[-1][0] + 1 else [(num, name)]
                if len(cur) > len(best):
                    best = cur
            s.update(kind="exr", source=[os.path.join(folder, n) for _, n in best], frames=len(best))
        else:
            continue
        s["paths"] = None
        out.append(s)
    return sorted(out, key=lambda s: s["hash"])


def plan(shots: list[dict], frames: int, segments: int, select_shots: int, eval_frames: int, seed: int,
         smoke: bool) -> list[dict]:
    rng = random.Random(seed)
    train = [s for s in shots if s["split"] == "train"]
    test = [s for s in shots if s["split"] in ("val", "test")]
    rng.shuffle(train)
    if smoke:
        select_shots = 1
    select, train = train[:select_shots], train[select_shots:]
    if smoke:
        train, test = train[:2], test[:1]
    jobs = []
    for role, group in (("train", train), ("select", select)):
        for s in group:
            n = s["frames"] if s["kind"] == "exr" else max(s["frames"], frames)
            if n < frames:
                continue
            starts = list(range(0, max(n - frames, 0) + 1, frames))
            rng.shuffle(starts)
            for k, st in enumerate(sorted(starts[: (1 if role == "select" else segments)])):
                jobs.append({"role": role, "shot": s, "start": st, "count": frames, "seed": rng.randrange(1 << 30),
                             "id": f"{s['hash']}_{st:05d}"})
    for s in test:
        n = s["frames"] if s["kind"] == "exr" else max(s["frames"], eval_frames)
        count = min(eval_frames, n) if s["kind"] == "exr" else eval_frames
        st = max(0, (n - count) // 2)
        jobs.append({"role": "test", "shot": s, "start": st, "count": count, "seed": rng.randrange(1 << 30),
                     "id": f"{s['hash']}_{st:05d}"})
    return jobs

# ---- one segment ----------------------------------------------------------------------------------------------------


def decode_yuv(path: str, w: int, h: int, bits: int) -> tuple[np.ndarray, np.ndarray]:
    fmt, dt = ("yuv420p", np.uint8) if bits == 8 else ("yuv420p10le", np.uint16)
    a = np.frombuffer(ffmpeg(["-i", path, "-f", "rawvideo", "-pix_fmt", fmt, "-"], out=True), dt)
    ny, nc = w * h, (w // 2) * (h // 2)
    n = a.size // (ny + 2 * nc)
    a = a[: n * (ny + 2 * nc)].reshape(n, ny + 2 * nc)
    y = a[:, :ny].reshape(n, h, w)
    uv = a[:, ny:].reshape(n, 2, h // 2, w // 2)
    return y, uv


def write_master(sdr: np.ndarray, path: str) -> None:
    n, h, w, _ = sdr.shape
    raw = np.round(np.clip(sdr, 0, 1) * 65535.0).astype("<u2").tobytes()
    ffmpeg(["-f", "rawvideo", "-pix_fmt", "rgb48le", "-s", f"{w}x{h}", "-r", "24", "-i", "-",
            "-vf", "scale=out_color_matrix=bt709:out_range=tv", "-pix_fmt", "yuv420p10le", "-c:v", "ffv1", "-level", "3"]
           + TAGS + ["-color_range", "tv", path], inp=raw)


def encode(master: str, out: str, args: list[str]) -> None:
    ffmpeg(["-i", master] + args + ["-pix_fmt", "yuv420p"] + TAGS + [out])


def draw_encode(rng: random.Random) -> tuple[str, list[str]]:
    preset = rng.choice(["veryfast", "fast", "medium", "medium", "slow"])
    if rng.random() < 0.55:
        crf = rng.randint(18, 34)
        return f"x264_crf{crf}_{preset}", ["-c:v", "libx264", "-preset", preset, "-crf", str(crf)]
    crf = rng.randint(20, 36)
    return f"x265_crf{crf}_{preset}", ["-c:v", "libx265", "-preset", preset, "-crf", str(crf), "-x265-params", "log-level=error"]


def segment(job: dict, out_root: str, crops: int) -> dict:
    s, role = job["shot"], job["role"]
    rng = random.Random(job["seed"])
    done = os.path.join(out_root, role, job["id"] + (".done" if role == "test" else ".npz"))
    if os.path.exists(done):
        return {"id": job["id"], "role": role, "skipped": True}
    t0 = time.time()
    if s["kind"] == "movie":
        cam = logc3_to_linear(read_movie(s["source"], job["start"], job["count"]))
    else:
        cam = read_exr(s["source"][job["start"]: job["start"] + job["count"]])
    ev = 0.0 if role == "test" else rng.uniform(-1.5, 0.5)
    grade = draw_grade(rng)   # every role: the held-out clips are graded too, each its own look
    sdr = display_sdr(cam, s["gamut"], ev, grade)
    del cam
    n, h, w, _ = sdr.shape
    h = h - (h % 2)   # 4:2:0 needs an even height
    sdr = sdr[:, :h]
    work = os.path.join(out_root, "_work", job["id"])
    os.makedirs(work, exist_ok=True)
    master = os.path.join(work, "master.mkv")
    write_master(sdr, master)
    del sdr
    info = {"id": job["id"], "role": role, "scene": s["hash"], "kind": s["kind"], "frames": n, "w": w, "h": h, "ev": ev,
            "grade": grade}
    if role == "test":
        dst = os.path.join(out_root, "test", job["id"])
        os.makedirs(dst, exist_ok=True)
        shutil.move(master, os.path.join(dst, "ref.mkv"))
        for name, args in TEST_ENCODES.items():
            encode(os.path.join(dst, "ref.mkv"), os.path.join(dst, name + ".mp4"), args)
        json.dump(info, open(os.path.join(dst, "info.json"), "w"))
        open(done, "w").close()
    else:
        name, args = draw_encode(rng)
        enc = os.path.join(work, "enc.mp4")
        encode(master, enc, args)
        ty, tuv = decode_yuv(master, w, h, 10)
        iy, iuv = decode_yuv(enc, w, h, 8)
        n = min(len(ty), len(iy))
        picks = []
        for _ in range(crops * 6):
            if len(picks) == crops:
                break
            y0 = rng.randrange(0, (h - CROP) // 16 + 1) * 16
            x0 = rng.randrange(0, (w - CROP) // 16 + 1) * 16
            c = ty[:n, y0:y0 + CROP, x0:x0 + CROP]
            if int(c.max()) - int(c.min()) < 8:   # all black (or all one colour): nothing to learn
                continue
            picks.append((y0, x0))
        if not picks:
            raise RuntimeError("no usable crop")
        sl = lambda a, y0, x0, k: a[:n, ..., y0 // k: (y0 + CROP) // k, x0 // k: (x0 + CROP) // k]
        np.savez(done.replace(".npz", ".tmp.npz"),
                 in_y=np.stack([sl(iy, y0, x0, 1) for y0, x0 in picks]),
                 in_uv=np.stack([sl(iuv, y0, x0, 2) for y0, x0 in picks]),
                 tg_y=np.stack([sl(ty, y0, x0, 1) for y0, x0 in picks]),
                 tg_uv=np.stack([sl(tuv, y0, x0, 2) for y0, x0 in picks]))
        os.replace(done.replace(".npz", ".tmp.npz"), done)
        info["encode"] = name
    shutil.rmtree(work, ignore_errors=True)
    info["seconds"] = round(time.time() - t0, 1)
    return info


def consolidate(out_root: str, role: str, frames: int) -> int:
    """The role's crops into memory-mappable arrays (train.py reads them): in_y (N,F,256,256) u8, in_uv (N,F,2,128,128)
    u8, tg_y and tg_uv u16 (10-bit codes)."""
    files = sorted(glob.glob(os.path.join(out_root, role, "*.npz")))
    files = [f for f in files if not f.endswith(".tmp.npz")]
    counts = []
    for f in files:
        with np.load(f) as z:
            counts.append(z["in_y"].shape[0] if z["in_y"].shape[1] == frames else 0)
    total = sum(counts)
    if total == 0:
        return 0
    arrs = {}
    shapes = {"in_y": ((total, frames, CROP, CROP), np.uint8), "in_uv": ((total, frames, 2, CROP // 2, CROP // 2), np.uint8),
              "tg_y": ((total, frames, CROP, CROP), np.uint16), "tg_uv": ((total, frames, 2, CROP // 2, CROP // 2), np.uint16)}
    for k, (shape, dt) in shapes.items():
        arrs[k] = np.lib.format.open_memmap(os.path.join(out_root, f"{role}_{k}.tmp.npy"), mode="w+", dtype=dt, shape=shape)
    i = 0
    for f, c in zip(files, counts):
        if not c:
            continue
        with np.load(f) as z:
            for k in arrs:
                arrs[k][i: i + c] = z[k]
        i += c
    for k, a in arrs.items():
        a.flush()
        del a
    arrs.clear()
    for k in shapes:
        os.replace(os.path.join(out_root, f"{role}_{k}.tmp.npy"), os.path.join(out_root, f"{role}_{k}.npy"))
    return total


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--records", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--workers", type=int, default=6)
    ap.add_argument("--frames", type=int, default=16)
    ap.add_argument("--segments", type=int, default=4, help="segments per training shot")
    ap.add_argument("--crops", type=int, default=6, help="crops per segment")
    ap.add_argument("--select-shots", type=int, default=8)
    ap.add_argument("--eval-frames", type=int, default=32)
    ap.add_argument("--seed", type=int, default=25)
    ap.add_argument("--smoke", action="store_true")
    a = ap.parse_args()
    shots = load_shots(a.records)
    if not shots:
        print("no usable shots in", a.records)
        return 1
    jobs = plan(shots, a.frames, a.segments, a.select_shots, a.eval_frames, a.seed, a.smoke)
    for r in ("train", "select", "test"):
        os.makedirs(os.path.join(a.out, r), exist_ok=True)
    summary = {r: sum(1 for j in jobs if j["role"] == r) for r in ("train", "select", "test")}
    print(f"shots {len(shots)} ({sum(s['kind'] == 'movie' for s in shots)} movies, {sum(s['kind'] == 'exr' for s in shots)} "
          f"EXR sequences); segments {summary}", flush=True)
    log = open(os.path.join(a.out, "build_log.jsonl"), "a", encoding="utf-8")
    failed = 0
    with ProcessPoolExecutor(max_workers=max(1, a.workers)) as pool:
        futs = {pool.submit(segment, j, a.out, a.crops): j for j in jobs}
        for k, fut in enumerate(as_completed(futs), 1):
            j = futs[fut]
            try:
                info = fut.result()
            except Exception as e:   # one bad shot does not stop the build
                failed += 1
                info = {"id": j["id"], "role": j["role"], "error": str(e)[-300:]}
            log.write(json.dumps(info) + "\n")
            log.flush()
            if k % 10 == 0 or k == len(jobs):
                print(f"  {k}/{len(jobs)} segments ({failed} failed)", flush=True)
    for r in ("train", "select"):
        print(f"{r}: {consolidate(a.out, r, a.frames)} crops", flush=True)
    print(f"test: {len(glob.glob(os.path.join(a.out, 'test', '*.done')))} clips", flush=True)
    if failed > len(jobs) // 4:
        print(f"too many segments failed ({failed} of {len(jobs)}): see {a.out}/build_log.jsonl")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
