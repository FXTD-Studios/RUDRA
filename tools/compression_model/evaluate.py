"""Step 25 (1.5): score a compression model against the registered gate
(configs/experiments/step25_compression_model_1_5.json, "gate").

Two sets, each pair (a 10-bit master, a web encode of it):
  test  build_data.py's held-out scenes (the records' val split: never trained on, never chosen on), with the three
        encodes the compression tests use: x264 CRF 20, x264 CRF 28, x265 CRF 30. The gate is scored here.
  dev   the 15 pairs of docs/COMPRESSION_FULL_CLEAN_2026-12-05.md (48 frames of 01V, 02V, 04V, 07V, 09V and fire in
        D:/video), made again as tools/compression_eval/prep.py makes them. The motion clean's gains there are
        tools/compression_eval/results/results.json's; the model must beat them on every pair.

Each encode is cleaned by the model (each frame with two each side, the ends repeated) and written as 10-bit 4:2:0
FFV1; both the encode and the cleaned copy are scored against the master with tools/compression_eval/metrics.py's
measures (SSIM here with OpenCV, not scikit-image). The model's own time per frame is measured on the GPU.

  python tools/compression_model/evaluate.py --checkpoint runs/step25_v1/best.pt --data G:/rudra_training/ccm_1_5 \
      --video D:/video --name step25_v1
"""
from __future__ import annotations

import argparse
import glob
import json
import os
import subprocess
import sys
import time

import numpy as np
import torch
import torch.nn.functional as F

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(REPO, "tools", "compression_eval"))
import metrics  # noqa: E402
from model import FRAMES, Net, apply  # noqa: E402

TAGS = ["-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", "-color_range", "tv"]
# The raw frames carry no colour tags. ffmpeg 7.1 and later negotiate colour space between filters, so an untagged
# input written with BT.709 tags gets converted (step25_roundtrip_probe: a do-nothing copy came back 1.2 levels off
# on average, 27 at worst). setparams tags the frames as what they are, so nothing converts them.
SETPARAMS = "setparams=range=tv:colorspace=bt709:color_primaries=bt709:color_trc=bt709"
DEV_CLIPS = ["01V", "02V", "04V", "07V", "09V", "fire"]
DEV_ENC = {
    "x264_crf28": ["-c:v", "libx264", "-preset", "medium", "-crf", "28", "-pix_fmt", "yuv420p"],
    "x265_crf30": ["-c:v", "libx265", "-preset", "medium", "-crf", "30", "-pix_fmt", "yuv420p", "-x265-params", "log-level=error"],
    "x264_crf20": ["-c:v", "libx264", "-preset", "medium", "-crf", "20", "-pix_fmt", "yuv420p"],
}
DEV_CRF20 = {"02V", "07V", "09V"}


def ff(args, **kw):
    return subprocess.run(["ffmpeg", "-v", "error", "-nostdin", "-y"] + args, check=True, **kw)


def size_of(path: str) -> tuple[int, int]:
    p = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height",
                        "-of", "csv=p=0", path], stdout=subprocess.PIPE, text=True, check=True)
    w, h = p.stdout.strip().split(",")[:2]
    return int(w), int(h)


def ssim(a: np.ndarray, b: np.ndarray) -> float:
    import cv2
    c1, c2 = 0.01 ** 2, 0.03 ** 2
    g = lambda x: cv2.GaussianBlur(x, (11, 11), 1.5)
    ma, mb = g(a), g(b)
    va, vb, cov = g(a * a) - ma * ma, g(b * b) - mb * mb, g(a * b) - ma * mb
    return float(np.mean(((2 * ma * mb + c1) * (2 * cov + c2)) / ((ma * ma + mb * mb + c1) * (va + vb + c2))))


def compare(ref: str, test: str, w: int, h: int) -> dict:
    """metrics.compare, at the clip's own size and with OpenCV's SSIM."""
    metrics.W, metrics.H = w, h
    out = {k: [] for k in ("psnr0", "psnr3", "ssim", "psnr_c", "grid", "ring", "flat", "flicker", "detail_t", "detail_r")}
    prev = None
    for i, ((ry, ru, rv), (ty, tu, tv)) in enumerate(zip(metrics.frames(ref), metrics.frames(test))):
        rd, td = metrics.disp(ry), metrics.disp(ty)
        out["psnr0"].append(metrics.psnr(rd, td))
        out["psnr3"].append(metrics.psnr(metrics.lift(rd), metrics.lift(td)))
        if i % 4 == 0:
            out["ssim"].append(ssim(rd.astype(np.float32), td.astype(np.float32)))
        out["psnr_c"].append(metrics.psnr(np.concatenate([ru, rv]) / 255.0, np.concatenate([tu, tv]) / 255.0))
        out["grid"].append(metrics.block_grid(np.clip(np.round(ty), 0, 255).astype(np.uint8)))
        ring, flat, texture = metrics.masks(ry)
        e = np.abs(ty - ry)
        out["ring"].append(float(e[ring].mean()) if ring.any() else 0.0)
        out["flat"].append(float(e[flat].mean()) if flat.any() else 0.0)
        if texture.any():
            out["detail_t"].append(float(metrics.hf(ty)[texture].mean()))
            out["detail_r"].append(float(metrics.hf(ry)[texture].mean()))
        if prev is not None:
            pr, pt, pflat = prev
            m = flat & pflat
            if m.any():
                out["flicker"].append(float(np.abs((ty - pt) - (ry - pr))[m].mean()))
        prev = (ry, ty, flat)
    res = {k: float(np.mean(v)) for k, v in out.items() if v and not k.startswith("detail")}
    res["detail"] = float(np.sum(out["detail_t"]) / max(np.sum(out["detail_r"]), 1e-9)) if out["detail_r"] else 1.0
    res["frames"] = len(out["psnr0"])
    return res


def decode8(path: str, w: int, h: int) -> tuple[np.ndarray, np.ndarray]:
    a = np.frombuffer(subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-f", "rawvideo", "-pix_fmt", "yuv420p", "-"],
                                     stdout=subprocess.PIPE, check=True).stdout, np.uint8)
    ny, nc = w * h, (w // 2) * (h // 2)
    n = a.size // (ny + 2 * nc)
    a = a[: n * (ny + 2 * nc)].reshape(n, ny + 2 * nc)
    return a[:, :ny].reshape(n, h, w), a[:, ny:].reshape(n, 2, h // 2, w // 2)


@torch.no_grad()
def clean(net: Net, enc: str, out: str, w: int, h: int, device: str) -> float:
    """The encode through the model into a 10-bit FFV1 copy. Returns the model's seconds a frame (GPU, synchronised)."""
    y8, uv8 = decode8(enc, w, h)
    n = len(y8)
    ph, pw = (-h) % 8, (-w) % 8
    yt = torch.from_numpy(np.array(y8)).to(device).float() / 255.0
    uvt = torch.from_numpy(np.array(uv8)).to(device).float() / 255.0
    if ph or pw:   # to a multiple of 8, by repeating the last rows and columns (chroma: half as many)
        yt = F.pad(yt.unsqueeze(1), (0, pw, 0, ph), mode="replicate").squeeze(1)
        uvt = F.pad(uvt, (0, pw // 2, 0, ph // 2), mode="replicate")
    amp = device.startswith("cuda")
    p = subprocess.Popen(["ffmpeg", "-v", "error", "-nostdin", "-y", "-f", "rawvideo", "-pix_fmt", "yuv420p10le",
                          "-s", f"{w}x{h}", "-r", "24", "-i", "-", "-vf", SETPARAMS, "-c:v", "ffv1", "-level", "3"] + TAGS + [out],
                         stdin=subprocess.PIPE)
    times = []
    for t in range(n):
        idx = [min(max(t + k - FRAMES // 2, 0), n - 1) for k in range(FRAMES)]
        if amp:
            torch.cuda.synchronize()
        t0 = time.perf_counter()
        with torch.autocast(device_type=device.split(":")[0], dtype=torch.bfloat16, enabled=amp):
            oy, ouv = apply(net, yt[idx].unsqueeze(0), uvt[idx].unsqueeze(0))
        if amp:
            torch.cuda.synchronize()
        times.append(time.perf_counter() - t0)
        oy = (oy[0, :h, :w] * 255.0 * 4.0).round().clamp(0, 1023).to(torch.int16).cpu().numpy().astype("<u2")
        ouv = (ouv[0, :, : h // 2, : w // 2] * 255.0 * 4.0).round().clamp(0, 1023).to(torch.int16).cpu().numpy().astype("<u2")
        p.stdin.write(oy.tobytes() + ouv.tobytes())
    p.stdin.close()
    if p.wait() != 0:
        raise RuntimeError("ffmpeg could not write " + out)
    return float(np.median(times[3:] if len(times) > 6 else times))


def identity_check(pair: dict, work: str, device: str) -> None:
    """A zero model (the tail starts at zero: output = input) through clean() and compare(): every gain must be 0.000.
    Anything else means this machine's ffmpeg changes the codes on the way, and no gate score is written
    (step25_v3: v2's first gate score lost 1.95 dB this way)."""
    w, h = size_of(pair["ref"])
    out = os.path.join(work, "_identity.mkv")
    clean(Net().to(device).eval(), pair["enc"], out, w, h, device)
    a, b = compare(pair["ref"], pair["enc"], w, h), compare(pair["ref"], out, w, h)
    os.remove(out)
    g = {k: b[k] - a[k] for k in ("psnr0", "psnr3", "psnr_c")}
    print(f"  do-nothing check on {pair['id']}: " + ", ".join(f"{k} {v:+.4f}" for k, v in g.items()), flush=True)
    if max(abs(v) for v in g.values()) >= 0.0005:
        raise SystemExit("the do-nothing check is not 0 dB: this ffmpeg changes the codes; no gate score written")


def dev_pairs(video: str, root: str, limit: int = 0) -> list[dict]:
    os.makedirs(root, exist_ok=True)
    pairs = []
    for c in DEV_CLIPS[:1] if limit else DEV_CLIPS:
        src = os.path.join(video, c + ".mp4")
        if not os.path.exists(src):
            print("  (dev: no", src + ")")
            continue
        ref = os.path.join(root, f"{c}_ref.mkv")
        if not os.path.exists(ref):
            ff(["-ss", "1", "-i", src, "-frames:v", "48", "-c:v", "ffv1", "-level", "3", "-pix_fmt", "yuv420p10le", ref])
        for name, args in DEV_ENC.items():
            if name == "x264_crf20" and c not in DEV_CRF20:
                continue
            enc = os.path.join(root, f"{c}_{name}.mp4")
            if not os.path.exists(enc):
                ff(["-i", ref] + args + ["-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", enc])
            pairs.append({"set": "dev", "id": f"{c}|{name}", "ref": ref, "enc": enc})
    return pairs


def test_pairs(data: str) -> list[dict]:
    pairs = []
    for d in sorted(glob.glob(os.path.join(data, "test", "*"))):
        if not os.path.isdir(d) or not os.path.exists(os.path.join(d, "ref.mkv")):
            continue
        for enc in sorted(glob.glob(os.path.join(d, "*.mp4"))):
            name = os.path.splitext(os.path.basename(enc))[0]
            pairs.append({"set": "test", "id": f"{os.path.basename(d)}|{name}", "ref": os.path.join(d, "ref.mkv"), "enc": enc})
    return pairs


def gate(test: list[dict], dev: list[dict], mctf: dict, fps: float) -> dict:
    d = lambda r, k: r["model"][k] - r["input"][k]
    g = {}
    if test:
        m0 = float(np.mean([d(r, "psnr0") for r in test])); m3 = float(np.mean([d(r, "psnr3") for r in test]))
        g["mean_gain0"], g["mean_gain3"] = m0, m3
        g["G1_mean_gain_1dB"] = m0 >= 1.0 and m3 >= 1.0
        g["G2_every_pair_better"] = all(d(r, "psnr0") > 0 and d(r, "psnr3") > 0 for r in test)
        g["mean_gain_chroma"] = float(np.mean([d(r, "psnr_c") for r in test]))
        g["G3_chroma_0_5dB"] = g["mean_gain_chroma"] >= 0.5
        crawl = [r["model"]["flicker"] / max(r["input"]["flicker"], 1e-9) - 1 for r in test]
        g["mean_crawl_change"] = float(np.mean(crawl))
        g["G4_crawl_down_25pc_none_worse"] = g["mean_crawl_change"] <= -0.25 and all(c <= 0 for c in crawl)
        g["detail_input"] = float(np.mean([r["input"]["detail"] for r in test]))
        g["detail_model"] = float(np.mean([r["model"]["detail"] for r in test]))
        g["G5_no_smoothing"] = g["detail_model"] >= g["detail_input"]
        g["ring_input"] = float(np.mean([r["input"]["ring"] for r in test]))
        g["ring_model"] = float(np.mean([r["model"]["ring"] for r in test]))
        g["G6_edges_no_worse"] = g["ring_model"] <= g["ring_input"]
    beats = []
    for r in dev:
        mc = mctf.get(r["id"] + "|mctf")
        base = mctf.get(r["id"] + "|input")
        if not mc or not base:
            continue
        beats.append(d(r, "psnr0") > mc["psnr0"] - base["psnr0"] and d(r, "psnr3") > mc["psnr3"] - base["psnr3"])
    g["dev_pairs_beaten"] = f"{sum(beats)} of {len(beats)}"
    g["G7_beats_motion_clean_every_dev_pair"] = bool(beats) and all(beats)
    g["fps_1080p"] = fps
    g["G8_5fps_1080p"] = fps >= 5.0
    keys = [k for k in g if k.startswith("G")]
    others = [k for k in keys if k != "G1_mean_gain_1dB"]
    if keys and all(g[k] for k in keys):
        g["verdict"] = "EXCELLENT (every gate passed)"
    elif test and g["mean_gain0"] >= 0.5 and g["mean_gain3"] >= 0.5 and all(g[k] for k in others):
        g["verdict"] = "VERY GOOD (+0.5 dB or more, every other gate passed); not excellent"
    else:
        g["verdict"] = "FAIL: not shipped (the motion clean stays)"
    return g


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--checkpoint", required=True)
    ap.add_argument("--data", required=True)
    ap.add_argument("--video", default="D:/video")
    ap.add_argument("--name", default="step25")
    ap.add_argument("--reports", default=os.path.join(REPO, "reports"))
    ap.add_argument("--device", default="cuda")
    ap.add_argument("--skip-identity", action="store_true", help="skip the do-nothing check (never for a gate score)")
    ap.add_argument("--limit", type=int, default=0, help="score only this many pairs of each set (the smoke run)")
    a = ap.parse_args()
    ck = torch.load(a.checkpoint, map_location=a.device)
    net = Net(**ck.get("arch", {})).to(a.device).eval()   # v2 checkpoints carry no arch: the default size
    net.load_state_dict(ck["net"])
    mctf = json.load(open(os.path.join(REPO, "tools", "compression_eval", "results", "results.json")))
    test = test_pairs(a.data)
    dev = dev_pairs(a.video, os.path.join(a.data, "dev"), a.limit)
    if a.limit:
        test, dev = test[: a.limit], dev[: a.limit]
    cache_path = os.path.join(a.data, "input_scores.json")
    cache = json.load(open(cache_path)) if os.path.exists(cache_path) else {}
    work = os.path.join(a.data, "_eval_" + a.name)
    os.makedirs(work, exist_ok=True)
    if (test + dev) and not a.skip_identity:
        identity_check((test + dev)[0], work, a.device)
    rows, fps_1080 = [], []
    for k, r in enumerate(test + dev, 1):
        w, h = size_of(r["ref"])
        if r["enc"] not in cache:
            cache[r["enc"]] = compare(r["ref"], r["enc"], w, h)
            json.dump(cache, open(cache_path, "w"))
        out = os.path.join(work, r["id"].replace("|", "_") + ".mkv")
        sec = clean(net, r["enc"], out, w, h, a.device)
        if h >= 1072:
            fps_1080.append(1.0 / max(sec, 1e-9))
        r.update(input=cache[r["enc"]], model=compare(r["ref"], out, w, h), seconds_a_frame=sec, size=f"{w}x{h}")
        os.remove(out)
        rows.append(r)
        print(f"  {k}/{len(test) + len(dev)} {r['set']} {r['id']}: {r['model']['psnr0'] - r['input']['psnr0']:+.3f} dB at +0, "
              f"{r['model']['psnr3'] - r['input']['psnr3']:+.3f} at +3, {sec * 1000:.0f} ms a frame", flush=True)
    t_rows = [r for r in rows if r["set"] == "test"]
    d_rows = [r for r in rows if r["set"] == "dev"]
    fps = float(np.median(fps_1080)) if fps_1080 else 0.0
    g = gate(t_rows, d_rows, mctf, fps)
    os.makedirs(a.reports, exist_ok=True)
    json.dump({"gate": g, "rows": rows, "checkpoint": a.checkpoint, "select": ck.get("select")},
              open(os.path.join(a.reports, f"{a.name}.json"), "w"), indent=1)
    md = [f"# {a.name}: the compression model against its gate", "",
          "Registered: `configs/experiments/step25_compression_model_1_5.json`. Gains are the cleaned copy's over the encode, "
          "against the 10-bit master (tools/compression_eval/metrics.py's measures).", "",
          f"**Verdict: {g['verdict']}**", "", "| gate | result |", "|---|---|"]
    md += [f"| {k} | {v if not isinstance(v, float) else round(v, 3)} |" for k, v in g.items() if k != "verdict"]
    for name, rs in (("Held-out test pairs", t_rows), ("Dev pairs (the motion clean's 15)", d_rows)):
        md += ["", f"## {name}", "", "| pair | input +0 / +3 dB | model gain +0 / +3 | chroma | crawl | detail in / out | motion clean +0 / +3 |",
               "|---|---|---|---|---|---|---|"]
        for r in rs:
            i, m = r["input"], r["model"]
            mc, base = mctf.get(r["id"] + "|mctf"), mctf.get(r["id"] + "|input")
            mcs = f"{mc['psnr0'] - base['psnr0']:+.2f} / {mc['psnr3'] - base['psnr3']:+.2f}" if mc and base else "-"
            md.append(f"| {r['id']} | {i['psnr0']:.2f} / {i['psnr3']:.2f} | {m['psnr0'] - i['psnr0']:+.2f} / {m['psnr3'] - i['psnr3']:+.2f} "
                      f"| {m['psnr_c'] - i['psnr_c']:+.2f} | {m['flicker'] / max(i['flicker'], 1e-9) - 1:+.0%} "
                      f"| {i['detail']:.2f} / {m['detail']:.2f} | {mcs} |")
    open(os.path.join(a.reports, f"{a.name}.md"), "w", encoding="utf-8").write("\n".join(md) + "\n")
    print("\n" + g["verdict"])
    print("report:", os.path.join(a.reports, f"{a.name}.md"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
