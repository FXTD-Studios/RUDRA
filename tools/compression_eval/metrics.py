"""Compare a cleaned (or degraded) clip with its 10-bit reference, frame by frame.

Reported (luma unless said, display codes 0-1 from limited range):
  psnr0      PSNR of Y at the exposure it has
  psnr3      PSNR of Y lifted +3 stops (BT.1886 2.4, x8, back): what a raised exposure / the HDR shadows show
  ssim       SSIM of Y (every 4th frame)
  psnr_c     PSNR of Cb and Cr together (4:2:0 planes)
  grid       block grid of 8-bit Y (1.00 clean)
  ring       mean error in flat pixels 2-6 px from a strong edge (mosquito / ringing), 8-bit codes
  flat       mean error in flat pixels far from edges (blocks, plateaus, noise), 8-bit codes
  flicker    mean error of the frame-to-frame change in flat pixels (crawl), 8-bit codes
  detail     high-frequency energy kept in textured areas, test / reference (1.00 = all of it)
usage: metrics.py REF TEST [--json out]
"""
import argparse, json, subprocess, sys
import numpy as np, cv2

W, H = 1920, 1080


def frames(path):
    p = subprocess.Popen(["ffmpeg", "-v", "error", "-i", path, "-f", "rawvideo", "-pix_fmt", "yuv420p16le", "-"],
                         stdout=subprocess.PIPE)
    ny, nc = W * H, (W // 2) * (H // 2)
    one = (ny + 2 * nc) * 2
    while True:
        b = p.stdout.read(one)
        if len(b) < one:
            break
        a = np.frombuffer(b, np.uint16).astype(np.float32) / 256.0   # 8-bit code units, fractional
        y = a[:ny].reshape(H, W)
        u = a[ny:ny + nc].reshape(H // 2, W // 2)
        v = a[ny + nc:].reshape(H // 2, W // 2)
        yield y, u, v
    p.wait()


def disp(y):   # limited-range 8-bit code units -> 0..1
    return np.clip((y - 16.0) / 219.0, 0, 1)


def lift(d):
    return np.minimum(1.0, d ** 2.4 * 8.0) ** (1 / 2.4)


def psnr(a, b, peak=1.0):
    m = float(np.mean((a - b) ** 2))
    return 99.0 if m <= 1e-12 else 10 * np.log10(peak * peak / m)


def block_grid(y8):
    d_h = np.abs(np.diff(y8.astype(np.int32), axis=1))
    d_v = np.abs(np.diff(y8.astype(np.int32), axis=0))
    eh = d_h[:, 7::8].sum() + d_v[7::8, :].sum()
    nh = d_h[:, 7::8].size + d_v[7::8, :].size
    oh = d_h.sum() + d_v.sum() - eh
    no = d_h.size + d_v.size - nh
    return (eh / nh) / max(oh / no, 1e-9)


def masks(ref_y):
    r = ref_y.astype(np.float32)
    gx = cv2.Sobel(r, cv2.CV_32F, 1, 0, ksize=3)
    gy = cv2.Sobel(r, cv2.CV_32F, 0, 1, ksize=3)
    g = np.sqrt(gx * gx + gy * gy)
    edge = (g > 120).astype(np.uint8)                       # strong edges (8-bit codes x Sobel gain)
    near = cv2.dilate(edge, np.ones((13, 13), np.uint8)) & ~cv2.dilate(edge, np.ones((5, 5), np.uint8)) & 1
    mean = cv2.blur(r, (5, 5))
    std = np.sqrt(np.maximum(cv2.blur(r * r, (5, 5)) - mean * mean, 0))
    flat_local = std < 2.0
    far = cv2.dilate(edge, np.ones((25, 25), np.uint8)) == 0
    ring = (near > 0) & flat_local
    flat = far & flat_local
    std7 = np.sqrt(np.maximum(cv2.blur(r * r, (7, 7)) - cv2.blur(r, (7, 7)) ** 2, 0))
    texture = (std7 > 4.0) & far
    return ring, flat, texture


def hf(y):
    return np.abs(y - cv2.GaussianBlur(y, (0, 0), 1.5))


def compare(ref, test, every_ssim=4):
    from skimage.metrics import structural_similarity
    out = {k: [] for k in ("psnr0", "psnr3", "ssim", "psnr_c", "grid", "ring", "flat", "flicker", "detail_t", "detail_r")}
    prev = None
    for i, ((ry, ru, rv), (ty, tu, tv)) in enumerate(zip(frames(ref), frames(test))):
        rd, td = disp(ry), disp(ty)
        out["psnr0"].append(psnr(rd, td))
        out["psnr3"].append(psnr(lift(rd), lift(td)))
        if i % every_ssim == 0:
            out["ssim"].append(structural_similarity(rd, td, data_range=1.0))
        out["psnr_c"].append(psnr(np.concatenate([ru, rv]) / 255.0, np.concatenate([tu, tv]) / 255.0))
        out["grid"].append(block_grid(np.clip(np.round(ty), 0, 255).astype(np.uint8)))
        ring, flat, texture = masks(ry)
        e = np.abs(ty - ry)
        out["ring"].append(float(e[ring].mean()) if ring.any() else 0.0)
        out["flat"].append(float(e[flat].mean()) if flat.any() else 0.0)
        if texture.any():
            out["detail_t"].append(float(hf(ty)[texture].mean()))
            out["detail_r"].append(float(hf(ry)[texture].mean()))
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


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("ref"); ap.add_argument("test"); ap.add_argument("--json")
    a = ap.parse_args()
    r = compare(a.ref, a.test)
    print(json.dumps({k: round(v, 4) for k, v in r.items()}))
    if a.json:
        json.dump(r, open(a.json, "w"))
