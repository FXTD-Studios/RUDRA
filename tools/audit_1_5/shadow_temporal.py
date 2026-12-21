"""Offline G02 temporal decoder rejection screen. No reference input in correction."""
import argparse
import json
from pathlib import Path
import tempfile

import cv2
import numpy as np

from shadow_siting import decoded, dev, encode, read_planes


def reversals(planes, stable, zero):
    n, h, w = zero.shape
    uv = planes[:, 4:]
    t, r, c = np.nonzero(stable & (zero[1:] != zero[:-1]))
    i, j = r//2, c//2
    u = np.clip(i + 2*(r%2)-1, 0, h//2-1)
    v = np.minimum(j+c%2, w//2-1)
    def taps(k):
        return np.stack([uv[k, :, a, b] for a, b in ((i,j),(u,j),(i,v),(u,v))], axis=1)
    a, b = taps(t), taps(t+1)
    own = (a[:, 0] == b[:, 0]).all(1)
    neighbor = own & (a != b).any((1,2))
    k = np.minimum(t+2, n-1)
    available = neighbor & (t+2 < n)
    back = available & (a == taps(k)).all((1,2))
    fixed = back & stable[k-1, r, c]
    dropout = fixed & zero[t+1, r, c]
    return dict(neighbor=int(neighbor.sum()), available=int(available.sum()), returned=int(back.sum()),
                unchanged=int(fixed.sum()), dropout=int(dropout.sum()),
                nonneutral=int((dropout & (a[:,0] != 128).any(1)).sum()))


def repair(planes, rgb, cuts=()):
    """Test isolated neighbor excursions without feeding corrected pixels back."""
    zero = rgb.max(-1) == 0
    n, h, w = zero.shape
    uv = planes[:, 4:]
    y = planes[:, :4].reshape(zero.shape)
    out = rgb.copy()
    for t in range(1, n-1):
        if t in cuts or t+1 in cuts:
            continue
        r, c = np.nonzero((zero[t-1] != zero[t]) & (zero[t-1] == zero[t+1])
                          & (y[t] == 16) & (y[t-1] == 16) & (y[t+1] == 16))
        i, j = r//2, c//2
        u = np.clip(i + 2*(r%2)-1, 0, h//2-1)
        v = np.minimum(j+c%2, w//2-1)
        valid = (rgb[t-1, r, c] == rgb[t+1, r, c]).all(1)
        valid &= (uv[t, :, i, j] == uv[t-1, :, i, j]).all(1)
        change = np.zeros(len(r), dtype=np.int16)
        for a, b, unique in ((i,j,True),(u,j,u!=i),(i,v,v!=j),(u,v,(u!=i)&(v!=j))):
            prev = uv[t-1, :, a, b]
            valid &= (prev == uv[t+1, :, a, b]).all(1)
            change += unique * np.abs(uv[t, :, a, b].astype(np.int16)-prev).sum(1)
        valid &= change == 1
        out[t, r[valid], c[valid]] = rgb[t-1, r[valid], c[valid]]
    return out


def stimuli():
    frames, cuts, kinds = [], [], []
    for color in np.eye(3, dtype=np.uint8):
        for level in (2, 4, 8):
            for size in (1, 2, 4, 8):
                for offset in (0, 1):
                    for mode in ("flash", "blink", "corner"):
                        cuts.append(len(frames))
                        for step in (-1, 0, 1):
                            im = np.zeros((64, 64, 3), np.uint8)
                            x = 30 + offset
                            if mode == "corner":
                                im[x+step:, x+step:] = level*color
                            elif (mode == "flash") == (step == 0):
                                im[x:x+size, x:x+size] = level*color
                            frames.append(im)
                            kinds.append(mode)
    return np.stack(frames), cuts, kinds


def controls(tmp):
    src, cuts, kinds = stimuli()
    path = tmp/"controls.mkv"
    encode(path, src, "yuv420p")
    rgb = decoded(path, src.shape)
    out = repair(read_planes(path, src.shape[:3]), rgb, cuts)
    changed = (out != rgb).any(-1)
    footprint = src.max(-1).reshape(-1, 3, 64, 64).max(1) > 0
    inside = changed & np.repeat(footprint, 3, axis=0)
    return {mode: dict(changed=int(changed[np.array(kinds)==mode].sum()),
                       inside=int(inside[np.array(kinds)==mode].sum()),
                       affected=int(changed.any((1,2))[np.array(kinds)==mode].sum()))
            for mode in sorted(set(kinds))}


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
    rgb = decoded(path, src.shape)
    planes = read_planes(path, peak.shape)
    cutfile = base/(dev.b0.clip_name(row)+".24.shipped.part.mkv.json")
    cuts = json.loads(cutfile.read_text())["scene_cuts"]
    report = dict(reversals=reversals(planes, stable, rgb.max(-1)==0), cuts=cuts)
    out = repair(planes, rgb, cuts)
    changed = (rgb != out).any(-1)
    same = ((src[1:-1] == src[:-2]) & (src[1:-1] == src[2:])).all(-1)
    report["modified"] = int(changed.sum())
    report["moving_or_varying"] = int((changed[1:-1] & ~same).sum())
    for name, data in (("auto", rgb), ("candidate", out)):
        zero = data.max(-1)==0
        report[name] = dict(leaks=int((black & ~zero).sum()), lost=int((dark & zero).sum()),
                            crossings=int(((zero[1:] != zero[:-1]) & stable).sum()),
                            mae=float(np.abs(data[dark].astype("f")/257-src[dark]).mean(dtype=np.float64)))
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--base", type=Path, default=Path("G:/datasets/g02_dev48_1_5"))
    args = parser.parse_args()
    args.out.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory() as tmp:
        checks = controls(Path(tmp))
    result = scene(args.base)
    result["controls"] = checks
    failures = [key for key, item in checks.items() if item["changed"]]
    for key, value in result["candidate"].items():
        if value > result["auto"][key] or (key == "crossings" and value == result["auto"][key]):
            failures.append(key)
    result["failures"] = failures
    print(result)
    (args.out/"summary.json").write_text(json.dumps(result, indent=2))
