"""Score a dead pixel finder on the sequences gen.py made.

For each delivery (lossless, ProRes 422 HQ, H.264 camera/web, HEVC web) the sensor sequences are encoded, the 12
frames the app picks (spread over the shot) are decoded to rgb24 as the app reads them, and the finder runs on the
faulted and the clean copy. A planted fault counts as visible when, in the delivered frames, it moves some pixel of
its 5x5 neighbourhood by at least VIS codes (median over the frames read).

usage: evaluate.py SEQDIR FINDER [--deliveries a,b] [--tag NAME]   (FINDER: path of a dpfind binary)
"""
import argparse, json, os, subprocess
import numpy as np

W, H = 1920, 1080
DELIVERIES = {
    "lossless": None,
    "prores422": ["-c:v", "prores_ks", "-profile:v", "3", "-pix_fmt", "yuv422p10le"],
    "h264_cam": ["-c:v", "libx264", "-preset", "fast", "-crf", "16", "-pix_fmt", "yuv420p"],
    "h264_web": ["-c:v", "libx264", "-preset", "fast", "-crf", "23", "-pix_fmt", "yuv420p"],
    "hevc_web": ["-c:v", "libx265", "-preset", "fast", "-crf", "26", "-pix_fmt", "yuv420p10le", "-x265-params", "log-level=error"],
}
VIS = 0.05


def encode(src, dst, args):
    if args is None or os.path.exists(dst):
        return
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", src] + args + [dst], check=True)


def picks(n, want=12):
    want = min(n, want)
    return sorted({int(round(k * (n - 1) / (want - 1))) for k in range(want)}) if want > 1 else [0]


def decode(path, idx, fmt):
    sel = "+".join(f"eq(n\\,{i})" for i in idx)
    out = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-vf", f"select='{sel}'", "-fps_mode", "passthrough",
                          "-f", "rawvideo", "-pix_fmt", fmt, "-"], check=True, capture_output=True).stdout
    return out


def run_finder(finder, raw, tmp, bpc=1):
    with open(tmp, "wb") as f:
        f.write(raw)
    out = subprocess.run([finder, str(W), str(H), tmp, str(bpc)], check=True, capture_output=True, text=True).stdout
    det = []
    for line in out.splitlines():
        if line.startswith("#"):
            continue
        p = line.split()
        det.append((int(p[0]), int(p[1]), int(p[2]), int(p[8]) if len(p) > 8 else 0))
    return det


def match(det, faults, r=2):
    hit = [False] * len(faults)
    fp = 0
    for (x, y, *_r) in det:
        ok = False
        for i, f in enumerate(faults):
            if abs(f["x"] - x) <= r and abs(f["y"] - y) <= r:
                hit[i] = True
                ok = True
        fp += not ok
    return hit, fp


def visibility(clean16, fault16, faults, nf):
    c = np.frombuffer(clean16, np.uint16).reshape(nf, H, W, 3).astype(np.float32) / 65535
    f = np.frombuffer(fault16, np.uint16).reshape(nf, H, W, 3).astype(np.float32) / 65535
    vis = []
    for fl in faults:
        x, y = fl["x"], fl["y"]
        d = np.abs(f[:, y - 2:y + 3, x - 2:x + 3, :] - c[:, y - 2:y + 3, x - 2:x + 3, :]).reshape(nf, -1).max(axis=1)
        vis.append(float(np.median(d)))
    return vis


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("seq"); ap.add_argument("finder")
    ap.add_argument("--deliveries", default=",".join(DELIVERIES)); ap.add_argument("--models", default="pixel,bayer")
    ap.add_argument("--frames", type=int, default=96); ap.add_argument("--json")
    a = ap.parse_args()
    faults = json.load(open(os.path.join(a.seq, "faults.json")))
    idx = picks(a.frames)
    results = []
    for model in a.models.split(","):
        for dname in a.deliveries.split(","):
            args = DELIVERIES[dname]
            paths = {}
            for kind in ("clean", "fault"):
                src = os.path.join(a.seq, f"{model}_{kind}.mkv")
                dst = src if args is None else os.path.join(a.seq, f"{model}_{kind}.{dname}.{'mov' if 'prores' in dname else 'mkv'}")
                encode(src, dst, args)
                paths[kind] = dst
            vis_cache = os.path.join(a.seq, f"vis_{model}_{dname}.json")
            if os.path.exists(vis_cache):
                vis = json.load(open(vis_cache))
            else:
                vis = visibility(decode(paths["clean"], idx, "rgb48le"), decode(paths["fault"], idx, "rgb48le"), faults, len(idx))
                json.dump(vis, open(vis_cache, "w"))
            tmp = os.path.join(a.seq, "_frames.raw")
            det_f = run_finder(a.finder, decode(paths["fault"], idx, "rgb24"), tmp)
            det_c = run_finder(a.finder, decode(paths["clean"], idx, "rgb24"), tmp)
            hit, fp = match(det_f, faults)
            still_true = sum(1 for d in det_f if d[3] and any(abs(f["x"] - d[0]) <= 2 and abs(f["y"] - d[1]) <= 2 for f in faults))
            still_false = sum(1 for d in det_c if d[3])
            visible = [v >= VIS for v in vis]
            obvious = [v >= 0.15 for v in vis]
            row = {"model": model, "delivery": dname, "faults": len(faults),
                   "visible": sum(visible), "found_visible": sum(h and v for h, v in zip(hit, visible)),
                   "obvious": sum(obvious), "found_obvious": sum(h and v for h, v in zip(hit, obvious)),
                   "found_any": sum(hit), "reported": len(det_f), "false_with_faults": fp, "false_on_clean": len(det_c),
                   "true_marked_still": still_true, "clean_marked_still": still_false}
            by = {}
            for fl, h, v in zip(faults, hit, visible):
                if not v:
                    continue
                k = fl["kind"]
                by.setdefault(k, [0, 0])
                by[k][0] += h; by[k][1] += 1
            row["by_kind"] = {k: f"{v[0]}/{v[1]}" for k, v in by.items()}
            results.append(row)
            print(f"{model:5s} {dname:9s} visible {row['found_visible']:2d}/{row['visible']:2d}  obvious "
                  f"{row['found_obvious']:2d}/{row['obvious']:2d}  reported {row['reported']:3d}  false {fp:3d}  "
                  f"false-on-clean {row['false_on_clean']:3d} (still {still_false})  true-marked-still {still_true}  {row['by_kind']}", flush=True)
    if a.json:
        json.dump(results, open(a.json, "w"), indent=1)


if __name__ == "__main__":
    main()
