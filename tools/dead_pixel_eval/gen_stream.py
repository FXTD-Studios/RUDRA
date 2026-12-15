"""gen.py's test sequences, one frame at a time and at the master's own size (A1, 10 Dec 2026).

Same arithmetic and the same random draws in the same order as gen.py (which held every frame as float32: 2.4 GB at
1080p), so at 1920x1080 with the same seed it writes the same bytes. Also writes meta.json (width, height, frames).

usage: gen_stream.py MASTER OUTDIR [--frames 96] [--seed 1] [--static] [--faults 60]
"""
import argparse, json, os, subprocess, sys
import numpy as np, cv2

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen  # noqa: E402  (plant, apply_sensor and the RGGB layout, sized below)


def probe(path):
    out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height",
                          "-of", "csv=p=0", path], check=True, capture_output=True, text=True).stdout
    w, h = (int(v) for v in out.strip().split(",")[:2])
    return w, h


def size_gen(w, h):
    """Point gen's module globals at this size (its functions read W, H and CH)."""
    gen.W, gen.H = w, h
    ch = np.zeros((h, w), np.int8)
    ch[0::2, 1::2] = 1
    ch[1::2, 0::2] = 1
    ch[1::2, 1::2] = 2
    gen.CH = ch


def frames(path, n, static, w, h):
    p = subprocess.Popen(["ffmpeg", "-v", "error", "-i", path, "-frames:v", str(1 if static else n),
                          "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"], stdout=subprocess.PIPE)
    one = w * h * 3 * 2
    got = 0
    first = None
    while got < (1 if static else n):
        b = p.stdout.read(one)
        if len(b) < one:
            break
        f = np.frombuffer(b, np.uint16).reshape(h, w, 3).astype(np.float32) / 65535.0
        got += 1
        if static:
            first = f
        else:
            yield f
    p.stdout.close()
    p.wait()
    if static and first is not None:
        for _ in range(n):
            yield first


def writer(path, w, h):
    return subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb48le", "-s", f"{w}x{h}",
                             "-r", "24", "-i", "-", "-c:v", "ffv1", "-level", "3", "-pix_fmt", "gbrp16le", path],
                            stdin=subprocess.PIPE)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("master"); ap.add_argument("out")
    ap.add_argument("--frames", type=int, default=96); ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--static", action="store_true"); ap.add_argument("--faults", type=int, default=60)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    w, h = probe(a.master)
    size_gen(w, h)
    rng = np.random.default_rng(a.seed)
    faults = gen.plant(rng, a.faults)
    json.dump(faults, open(os.path.join(a.out, "faults.json"), "w"))
    names = ("pixel_clean", "pixel_fault", "bayer_clean", "bayer_fault")
    part = {k: os.path.join(a.out, f"{k}.part{os.getpid()}.mkv") for k in names}   # renamed when complete
    ws = {k: writer(part[k], w, h) for k in names}
    n = 0
    for f in frames(a.master, a.frames, a.static, w, h):
        lin = np.clip(f, 0, 1) ** 2.4
        noise = rng.normal(0, 1, lin.shape).astype(np.float32) * (0.0015 + 0.01 * np.sqrt(lin))
        lin = np.clip(lin + noise, 0, 1)
        outs = {"pixel_clean": gen.apply_sensor(lin, [], "pixel"), "pixel_fault": gen.apply_sensor(lin, faults, "pixel"),
                "bayer_clean": gen.apply_sensor(lin, [], "bayer"), "bayer_fault": gen.apply_sensor(lin, faults, "bayer")}
        for k, v in outs.items():
            ws[k].stdin.write((np.clip(v, 0, 1) * 65535 + 0.5).astype(np.uint16).tobytes())
        n += 1
    for p in ws.values():
        p.stdin.close(); p.wait()
    if any(p.returncode for p in ws.values()):
        sys.exit("an FFV1 writer failed")
    for k in names:
        os.replace(part[k], os.path.join(a.out, k + ".mkv"))
    json.dump({"width": w, "height": h, "frames": n, "master": os.path.basename(a.master), "static": a.static,
               "seed": a.seed}, open(os.path.join(a.out, "meta.json"), "w"))
    print("frames", n, "faults", len(faults), "size", w, h)


if __name__ == "__main__":
    main()
