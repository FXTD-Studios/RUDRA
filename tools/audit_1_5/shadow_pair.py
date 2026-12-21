"""G02 amendment 8. Trace signed changes on the fixed amendment 7 coordinates."""
import argparse
import hashlib
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import tempfile

import cv2
import numpy as np

from shadow_detail import ShadowDetail, dev
from tools.t3.shadow_input import decoded
from rudra.qa.hdr_qa import W2020
from rudra.video import transfer_to_linear


def direction(pair, ref):
    sign = (pair[:, 1]-pair[:, 0])*np.sign(ref)
    return np.sign(sign).astype(int)


def trace(row, base, work, root, out):
    name = dev.b0.clip_name(row)
    samples = np.loadtxt(root/"g02-reference"/(name+".csv"), delimiter=",", skiprows=1)
    _, _, _, a, b, x, y = samples.T
    mask = (np.abs(np.log2(y/x)) > .10) & ((b-a)*(y-x) < 0)
    samples = samples[mask]
    t, r, c = samples[:, :3].astype(int).T
    ref = samples[:, 6]-samples[:, 5]
    shape = (48, 720, 1280, 3)
    src = np.stack([cv2.cvtColor(cv2.imread(p), cv2.COLOR_BGR2RGB) for p in row["sdr_frames"]])
    if src.shape != shape:
        raise ValueError(name)
    linear = transfer_to_linear(np.arange(65536)/65535., "rec709")
    pq = dev.b0.pq_to_nits(np.arange(65536)/65535.).astype(np.float32)
    data = {}
    summary = dict(clip=name, pairs=len(t))

    def measure(label, frames, variant=None):
        if frames.shape != shape:
            raise ValueError(label)
        meter = ShadowDetail() if variant else None
        pair = np.full((len(t), 2), np.nan)
        changed = np.zeros(len(t), bool)
        for i, frame in enumerate(frames):
            if variant:
                nits = pq[frame]
                meter.add(nits, frame_number=i, source_codes=src[i])
                light = nits @ W2020
            else:
                codes = frame.astype(np.uint16)*257 if label == "png" else frame
                light = linear[codes] @ np.array([.2126, .7152, .0722])
            area = cv2.resize(light, (960, 540), interpolation=cv2.INTER_AREA)
            for j in (0, 1):
                select = t == i+1-j
                pair[select, j] = area[r[select], c[select]]
            if i:
                diff = (frame != frames[i-1]).any(-1).astype(np.float32)
                moved = cv2.resize(diff, (960, 540), interpolation=cv2.INTER_AREA)
                changed[select] = moved[r[select], c[select]] > 0
        if not np.isfinite(pair).all():
            raise ValueError(label)
        data[label] = pair
        d = direction(pair, ref)
        summary[label] = dict(opposite=int((d < 0).sum()), same_direction=int((d > 0).sum()),
                              flat=int((d == 0).sum()), rgb_unchanged=int((~changed).sum()),
                              zero_endpoint=int((pair.min(1) == 0).sum()))
        if variant:
            record = json.loads((root/"pq-acceptance-g02"/f"{name}.24.{variant}.json").read_text())
            p95 = dev.b0m.band_p95(meter.report())["shadows"]
            if record["p95"]["shadows"] != p95:
                raise ValueError((name, label, p95))
            summary[label]["p95"] = p95
        return changed

    if measure("png", src).any():
        raise ValueError("Source mask mismatch")
    for fmt, folder, suffix, variant in (("420", base, "", "shipped"), ("444", work, ".yuv444p", "yuv444_in")):
        changed = measure("sdr"+fmt, decoded(folder/f"{name}.24{suffix}.sdr.mkv", shape))
        measure("hdr"+fmt, dev.decode_codes(folder/f"{name}.24.{variant}.master.mkv", 1280, 720), variant)
        hdr = data["hdr"+fmt]
        opp = direction(hdr, ref) < 0
        large = (hdr.min(1) > 0) & (hdr[:, 1] != hdr[:, 0])
        large[large] = np.abs(np.log2(hdr[large, 1]/hdr[large, 0])) > .10
        summary["hdr"+fmt].update(opposite_over=int((opp & large).sum()),
                                  unchanged_input_opposite_over=int((~changed & opp & large).sum()))
    np.testing.assert_allclose(data["hdr420"], samples[:, 3:5], rtol=1e-6, atol=0)
    header = ["frame", "row", "column", "ref_old", "ref_new"]
    for label in data:
        header.extend([label+"_old", label+"_new"])
    np.savetxt(out/(name+".csv"), np.column_stack([samples[:, :3], samples[:, 5:], *data.values()]),
               delimiter=",", header=",".join(header), comments="", fmt="%.15g")
    print(summary, flush=True)
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--base", type=Path, default=Path("G:/datasets/g02_dev48_1_5"))
    parser.add_argument("--cli", type=Path, default=Path("build/rc1_app_audit/cli/Release/rudra-native.exe"))
    parser.add_argument("--existing", type=Path, help="Use already rendered 444 files")
    args = parser.parse_args()
    cv2.setNumThreads(1)
    targets = json.loads((args.base/"g02_phase_a_clips.json").read_text())["fail"]
    rows = [r for r in dev.all_clips(args.base/"phase_a_manifest.jsonl") if dev.b0.clip_name(r) in targets]
    out = args.root/"g02-pair"
    out.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(max_workers=3) as pool:
        work = args.existing or Path(tmp)
        if not args.existing:
            if hashlib.sha256(args.cli.read_bytes()).hexdigest() != "639f3de47cc64ce54408c20df3103337fb5f185b506a24218e2d926ca43762a5":
                raise ValueError("RC1 CLI mismatch")
            list(pool.map(lambda row: dev.render_one(args.cli.resolve(), row, work, 24, "yuv444_in"), rows))
        results = list(pool.map(lambda row: trace(row, args.base, work, args.root, out), rows))
    if sorted(s["clip"] for s in results) != sorted(targets) or sum(s["pairs"] for s in results) != 2070:
        raise ValueError("Selection mismatch")
    (out/"summary.json").write_text(json.dumps(results, indent=2))


if __name__ == "__main__":
    main()
