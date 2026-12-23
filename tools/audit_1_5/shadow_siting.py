"""G02 decoder diagnostic. Compare moving edges and the failing development source."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile

import cv2
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.t3 import g02_dev48 as dev
from tools.t3.shadow_input import decoded

OPTIONS = {"auto": "", **{f"{f}_{p}": f":filter={f}:chromalin={p}"
                          for f in ("bilinear", "point", "bicubic") for p in ("left", "center")}}


def decode(path, shape, option):
    vf = ("zscale=matrixin=709:rangein=limited:matrix=gbr:range=full" + option
          + ",format=gbrp16le,format=rgb48le")
    data = subprocess.check_output(["ffmpeg", "-v", "error", "-xerror", "-nostdin",
                                    "-noautorotate", "-i", path, "-map", "0:v:0", "-vf", vf,
                                    "-fps_mode", "passthrough", "-pix_fmt", "rgb48le",
                                    "-f", "rawvideo", "pipe:1"])
    return np.frombuffer(data, "<u2").reshape(shape)


def encode(path, src, fmt):
    subprocess.run(["ffmpeg", "-v", "error", "-xerror", "-f", "rawvideo", "-pix_fmt", "rgb24",
                    "-s", "64x64", "-r", "24", "-i", "-", "-vf",
                    "scale=out_color_matrix=bt709:out_range=tv", "-c:v", "ffv1", "-pix_fmt", fmt,
                    "-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709",
                    "-color_range", "tv", path], input=src.tobytes(), check=True)


def location(path):
    return subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", "v:0",
                                    "-show_entries", "stream=chroma_location", "-of", "csv=p=0",
                                    path], text=True).strip()


def adaptive(path, shape):
    """Suppress only isolated diagonal one-code spill into a neutral Y16 pixel."""
    rgb = decode(path, shape, OPTIONS["bilinear_center"]).copy()
    planes = read_planes(path, shape[:3])
    for frame, p in zip(rgb, planes, strict=True):
        suppress_diagonal(frame, p)
    return rgb


def suppress_diagonal(frame, p):
    h, w = frame.shape[:2]
    r, c = np.nonzero(p[:4].reshape(h, w) == 16)
    uv = p[4:]
    i, j = r//2, c//2
    u = np.clip(i + 2*(r%2) - 1, 0, h//2-1)
    v = np.clip(j + 2*(c%2) - 1, 0, w//2-1)
    neutral = (uv == 128).all(0)
    tiny = np.abs(uv[:, u, v].astype(np.int16)-128).sum(0) == 1
    discard = neutral[i, j] & neutral[u, j] & neutral[i, v] & tiny
    frame[r[discard], c[discard]] = 0


def read_planes(path, shape):
    n, h, w = shape
    raw = subprocess.check_output(["ffmpeg", "-v", "error", "-xerror", "-i", path,
                                   "-pix_fmt", "yuv420p", "-f", "rawvideo", "pipe:1"])
    return np.frombuffer(raw, np.uint8).reshape(n, 6, h//2, w//2)


def trace(path, stable, zero):
    """Split unchanged faint pairs by changing taps in the left bilinear footprint."""
    n, h, w = zero.shape
    planes = read_planes(path, zero.shape)
    y = planes[:, :4].reshape(zero.shape)
    uv = planes[:, 4:]
    t, r, c = np.nonzero(stable)
    cross = zero[t, r, c] != zero[t+1, r, c]
    row, col = r//2, c//2
    other = np.clip(row + (r%2)*2 - 1, 0, h//2-1)
    right = np.minimum(col + 1, w//2-1)

    def changed(i, j):
        return (uv[t, :, i, j] != uv[t+1, :, i, j]).any(1)

    own = changed(row, col)
    neighbor = ((other != row) & changed(other, col)) | (
        (c%2 == 1) & (right != col) & (changed(row, right) | changed(other, right)))
    luma = y[t, r, c] != y[t+1, r, c]
    flags = own.astype(int) + 2*neighbor + 4*luma
    names = ["none", "own", "neighbor", "both", "y", "y_own", "y_neighbor", "all"]
    return {name: [int((flags == i).sum()), int(((flags == i) & cross).sum())]
            for i, name in enumerate(names)}


def edges(folder):
    colors = [(4, 4, 4), (4, 0, 0), (0, 4, 0), (0, 0, 4),
              (8, 0, 0), (0, 8, 0), (0, 0, 8)]
    pos = list(range(24, 40)) + list(range(38, 23, -1))
    src = np.zeros((len(colors), 2, len(pos), 64, 64, 3), np.uint8)
    for i, color in enumerate(colors):
        for t, x in enumerate(pos):
            src[i, 0, t, :, x:] = color
            src[i, 1, t, x:, :] = color
    src = src.reshape(-1, 64, 64, 3)
    path = folder/"edge.mkv"
    ref = folder/"ref.mkv"
    encode(path, src, "yuv420p")
    encode(ref, src, "yuv444p")
    auto = decoded(path, src.shape)
    results = {"location": location(path)}
    for name, option in {"ref444": "", **OPTIONS, "adaptive": None}.items():
        rgb = (adaptive(path, src.shape) if name == "adaptive" else
               decode(ref if name == "ref444" else path, src.shape, option))
        if name == "auto":
            np.testing.assert_array_equal(rgb, auto)
        results[name] = dict(matches_auto=bool(np.array_equal(rgb, auto)))
        planes = rgb.reshape(len(colors), 2, len(pos), 64, 64, 3)
        np.testing.assert_array_equal(planes, planes[:, :, ::-1])
        for label, indices in [("neutral", range(1)), ("color", range(1, len(colors)))]:
            leaks = missing = shifted = count = 0
            error = 0.
            for i in indices:
                for axis in range(2):
                    line = planes[i, axis]
                    line = (line[:, 32] if axis == 0 else line[:, :, 32]) / 257.
                    on = np.arange(64)[None, :] >= np.array(pos)[:, None]
                    peak = line.max(-1)
                    leaks += int(np.sum((peak > 0) & ~on))
                    missing += int(np.sum((peak == 0) & on))
                    channel = int(np.argmax(colors[i]))
                    above = line[:, :, channel] >= max(colors[i])/2
                    if not above.any(1).all():
                        raise ValueError("Lost plateau")
                    shifted += int(np.sum(above.argmax(1) != pos))
                    count += len(pos)
                    error += float(np.abs(line - on[:, :, None]*colors[i]).sum())
            results[name][label] = dict(leaks=leaks, lost=missing, shifted=shifted,
                                        profiles=count, mae=error/(count*64*3))
    return results


def scene(base):
    row, = [r for r in dev.all_clips(base/"phase_a_manifest.jsonl")
            if "syferfontein_18d" in dev.b0.clip_name(r)]
    path = base/(dev.b0.clip_name(row)+".24.sdr.mkv")
    src = np.stack([cv2.cvtColor(cv2.imread(p), cv2.COLOR_BGR2RGB) for p in row["sdr_frames"]])
    assert src.shape == (48, 720, 1280, 3)
    peak = src.max(-1)
    dark = (peak > 0) & (peak <= 8)
    black = peak == 0
    stable = dark[1:] & (src[1:] == src[:-1]).all(-1)
    results = dict(location=location(path), faint=int(dark.sum()), black=int(black.sum()),
                   stable=int(stable.sum()))
    # Count indistinguishable local inputs without assuming a chroma siting.
    planes = read_planes(path, peak.shape)
    y = planes[:, :4].reshape(peak.shape)
    neutral = (planes[:, 4:] == 128).all(1)
    flat = neutral & (y.reshape(len(src), 360, 2, 640, 2) == 16).all((2, 4))
    blocks = peak.reshape(len(src), 360, 2, 640, 2)
    bright = blocks.max((2, 4))
    mixed = flat & (bright > 0) & (bright <= 8) & (blocks.min((2, 4)) == 0)
    results["neutral_blocks"] = dict(total=int(flat.sum()), black=int((flat & (bright == 0)).sum()),
                                     mixed=int(mixed.sum()), faint=int((flat & (bright > 0)
                                                                         & (bright <= 8)).sum()))
    del planes, y
    for name, option in {**OPTIONS, "adaptive": None}.items():
        rgb = adaptive(path, src.shape) if name == "adaptive" else decode(path, src.shape, option)
        zero = rgb.max(-1) == 0
        if name == "auto":
            results["tap_counts"] = trace(path, stable, zero)
        err = np.abs(rgb[dark].astype("f")/257 - src[dark])
        results[name] = dict(leaks=int((black & ~zero).sum()), lost=int((dark & zero).sum()),
                             crossings=int(((zero[1:] != zero[:-1]) & stable).sum()),
                             mae=float(err.mean(dtype=np.float64)))
        del rgb, err
        print(name, results[name], flush=True)
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--base", type=Path, default=Path("G:/datasets/g02_dev48_1_5"))
    args = parser.parse_args()
    args.out.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory() as tmp:
        report = edges(Path(tmp))
    print({k: v["color"] for k, v in report.items() if isinstance(v, dict)}, flush=True)
    (args.out/"edges.json").write_text(json.dumps(report, indent=2))
    data = scene(args.base)
    failures = []
    for group in ("neutral", "color"):
        new = report["adaptive"][group]
        if new["shifted"] or new["lost"] or new["leaks"] > report["auto"][group]["leaks"]:
            failures.append(group)
    for key, value in data["adaptive"].items():
        if value > data["auto"][key] or (key == "crossings" and value == data["auto"][key]):
            failures.append(key)
    data["failures"] = failures
    print("Rejected" if failures else "SDR screen only", failures)
    (args.out/"scene.json").write_text(json.dumps(data, indent=2))
