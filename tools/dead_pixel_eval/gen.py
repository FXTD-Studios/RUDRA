"""Make test sequences for RUDRA's dead pixel finder from a master clip.

A sensor is simulated in linear light: the master's display codes (BT.1886, gamma 2.4) are linearised, sampled to an
RGGB Bayer mosaic, faults are planted on photosites (or on whole pixels for the 'pixel' model, the unit test's), the
mosaic is demosaiced (OpenCV edge-aware), and the result is encoded back to display codes. Writes clean and faulted
sequences as lossless 16-bit FFV1, plus faults.json.

usage: gen.py MASTER OUTDIR [--frames 96] [--seed 1] [--static]
"""
import argparse, json, os, subprocess, sys
import numpy as np, cv2

W, H = 1920, 1080


def read_frames(path, n, static):
    p = subprocess.Popen(["ffmpeg", "-v", "error", "-i", path, "-frames:v", str(1 if static else n),
                          "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"], stdout=subprocess.PIPE)
    one = W * H * 3 * 2
    frames = []
    while True:
        b = p.stdout.read(one)
        if len(b) < one:
            break
        frames.append(np.frombuffer(b, np.uint16).reshape(H, W, 3).astype(np.float32) / 65535.0)
    p.wait()
    if static:   # a locked-off camera: the same picture, only fresh sensor noise each frame
        frames = frames * n
    return frames


def writer(path):
    return subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb48le", "-s", f"{W}x{H}",
                             "-r", "24", "-i", "-", "-c:v", "ffv1", "-level", "3", "-pix_fmt", "gbrp16le", path],
                            stdin=subprocess.PIPE)


CH = np.zeros((H, W), np.int8)   # RGGB: which channel each photosite holds
CH[0::2, 0::2] = 0
CH[0::2, 1::2] = 1
CH[1::2, 0::2] = 1
CH[1::2, 1::2] = 2


def plant(rng, n):
    kinds = (["hot_full"] * 3 + ["hot_mid"] * 3 + ["hot_weak"] * 2 + ["dead"] * 2 + ["couplet"] * 2)
    faults = []
    for i in range(n):
        k = kinds[i % len(kinds)]
        x, y = int(rng.integers(8, W - 8)), int(rng.integers(8, H - 8))
        faults.append({"x": x, "y": y, "kind": k, "ch": int(CH[y, x])})
    return faults


def apply_sensor(lin, faults, model):
    """lin: HxWx3 linear. model 'bayer' or 'pixel'. Returns display codes HxWx3 (0-1)."""
    if model == "pixel":
        out = lin.copy()
        for f in faults:
            x, y, k = f["x"], f["y"], f["kind"]
            if k == "hot_full": out[y, x, :] = 1.0
            elif k == "hot_mid": out[y, x, :] = np.minimum(1.0, out[y, x, :] + 0.25)
            elif k == "hot_weak": out[y, x, :] = np.minimum(1.0, out[y, x, :] + 0.06)
            elif k == "dead": out[y, x, :] = 0.0
            elif k == "couplet": out[y, x:x + 2, f["ch"]] = 1.0   # stuck channel on two pixels
        return np.clip(out, 0, 1) ** (1 / 2.4)
    mos = np.take_along_axis(lin, CH[..., None].astype(np.int64), axis=2)[..., 0].copy()
    for f in faults:
        x, y, k = f["x"], f["y"], f["kind"]
        if k == "hot_full": mos[y, x] = 1.0
        elif k == "hot_mid": mos[y, x] = min(1.0, mos[y, x] + 0.25)
        elif k == "hot_weak": mos[y, x] = min(1.0, mos[y, x] + 0.06)
        elif k == "dead": mos[y, x] = 0.0
        elif k == "couplet": mos[y, x] = 1.0; mos[y, x + 1] = 1.0
    m16 = np.clip(mos * 65535 + 0.5, 0, 65535).astype(np.uint16)
    rgb = cv2.cvtColor(m16, cv2.COLOR_BayerBG2RGB_EA)   # OpenCV's BG pattern name = RGGB starting at (0,0)
    return np.clip(rgb.astype(np.float32) / 65535.0, 0, 1) ** (1 / 2.4)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("master"); ap.add_argument("out")
    ap.add_argument("--frames", type=int, default=96); ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--static", action="store_true"); ap.add_argument("--faults", type=int, default=60)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    rng = np.random.default_rng(a.seed)
    faults = plant(rng, a.faults)
    json.dump(faults, open(os.path.join(a.out, "faults.json"), "w"))
    frames = read_frames(a.master, a.frames, a.static)
    ws = {name: writer(os.path.join(a.out, name + ".mkv")) for name in
          ("pixel_clean", "pixel_fault", "bayer_clean", "bayer_fault")}
    for i, f in enumerate(frames):
        lin = np.clip(f, 0, 1) ** 2.4
        noise = rng.normal(0, 1, lin.shape).astype(np.float32) * (0.0015 + 0.01 * np.sqrt(lin))  # shot + read noise
        lin = np.clip(lin + noise, 0, 1)
        outs = {"pixel_clean": apply_sensor(lin, [], "pixel"), "pixel_fault": apply_sensor(lin, faults, "pixel"),
                "bayer_clean": apply_sensor(lin, [], "bayer"), "bayer_fault": apply_sensor(lin, faults, "bayer")}
        for k, v in outs.items():
            ws[k].stdin.write((np.clip(v, 0, 1) * 65535 + 0.5).astype(np.uint16).tobytes())
    for w in ws.values():
        w.stdin.close(); w.wait()
    print("frames", len(frames), "faults", len(faults))


if __name__ == "__main__":
    main()
