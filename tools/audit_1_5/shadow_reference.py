"""Compare G02 shadow failures to co-timed linear HDR reference frames."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import cv2
import numpy as np

from shadow_detail import ShadowDetail, dev
from pipeline import hdr_io
import step9_baselines as b9
import step10_baselines as s10


class ReferenceMeter(ShadowDetail):
    def __init__(self):
        super().__init__()
        self.current = None
        self.samples = []

    def observe(self, frame, src, reference, number):
        self.previous, self.current = self.current, reference
        self.number = number
        self.add(frame, frame_number=number, source_codes=src)

    def _bands(self, codes, pcodes, y, py, still_other):
        super()._bands(codes, pcodes, y, py, still_other)
        lo = self.cfg["band_lower_codes"]
        top = codes.max(-1)
        keep = (top >= lo["shadows"]) & (top < lo["midtones"]) & still_other & (y > 0) & (py > 0)
        keep[keep] = np.abs(np.log2(y[keep])-np.log2(py[keep])) > .10
        r, c = np.nonzero(keep)
        old, new = [cv2.resize(a, y.shape[::-1], interpolation=cv2.INTER_AREA)[keep]
                    for a in (self.previous, self.current)]
        self.samples.append(np.column_stack((np.full(len(r), self.number), r, c,
                                             py[keep], y[keep], old, new)))


def summarize(samples):
    _, _, _, a, b, old, new = samples.T
    if not np.isfinite(samples).all() or (samples[:, 3:] < 0).any():
        raise ValueError("Invalid luminance")
    valid = (old > 0) & (new > 0)
    step = np.log2(b[valid])-np.log2(a[valid])
    ref = np.log2(new[valid])-np.log2(old[valid])
    motion = np.abs(ref) > .10
    residual = np.abs(step-ref)
    return dict(above=len(a), reference_zero=int((~valid).sum()),
                quiet=int((~motion).sum()), moving=int(motion.sum()),
                opposite=int((motion & (step*ref < 0)).sum()),
                matches=int((residual <= .10).sum()),
                excess=int((np.abs(step) > np.abs(ref)+.10).sum()),
                median_abs_step=float(np.median(np.abs(step))) if len(step) else None,
                median_abs_reference=float(np.median(np.abs(ref))) if len(step) else None,
                median_abs_residual=float(np.median(residual)) if len(step) else None,
                below_storage_floor=int((np.maximum(old, new) < .005).sum()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--base", type=Path, default=Path("G:/datasets/g02_dev48_1_5"))
    args = parser.parse_args()
    args.out.mkdir(exist_ok=True, parents=True)
    cv2.setNumThreads(1)
    config = args.base.parent/"corpora/rudra_g02_dev48_1_5/_ingest_config.json"
    storage = hdr_io.HDRStorage.from_dict(json.loads(config.read_text())["storage"])
    targets = json.loads((args.base/"g02_phase_a_clips.json").read_text())["fail"]
    rows = dev.all_clips(args.base/"phase_a_manifest.jsonl")
    expected = {r["clip"]: r for r in map(json.loads,(args.base/"g02_dev48_scores.jsonl").read_text().splitlines())
                if r.get("variant") == "shipped" and r.get("fps") == 24}
    lut = dev.b0.pq_to_nits(np.arange(65536)/65535.).astype(np.float32)
    weights = s10.M709_2020.T.astype(np.float64) @ b9.W2020

    def run(row):
        name = dev.b0.clip_name(row)
        raw = dev.decode_codes(args.base/f"{name}.24.shipped.master.mkv",1280,720)
        meter = ReferenceMeter()
        for i, (sp, tp, frame) in enumerate(zip(row["sdr_frames"], row["hdr_frames"], raw, strict=True)):
            src = cv2.cvtColor(cv2.imread(sp, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB)
            truth = hdr_io.decode_hdr_u16(cv2.cvtColor(cv2.imread(tp, cv2.IMREAD_UNCHANGED),
                                                       cv2.COLOR_BGR2RGB), storage)
            if truth.shape != frame.shape or src.shape != frame.shape:
                raise ValueError("Frame size mismatch")
            meter.observe(lut[frame], src, (truth @ weights)*storage.diffuse_white_nits, i)
        samples = np.concatenate(meter.samples)
        p95 = dev.b0m.band_p95(meter.report())["shadows"]
        if p95 != expected[name]["p95"]["shadows"] or len(samples) != len(np.concatenate(meter.failures)):
            raise ValueError(name)
        np.savetxt(args.out/(name+".csv"), samples, delimiter=",", comments="",
                   header="frame,row,column,previous_nits,current_nits,reference_previous_nits,reference_current_nits",
                   fmt=["%d"]*3+["%.12g"]*4)
        result = dict(clip=name, pairs=meter.pairs, p95=p95, **summarize(samples))
        print(result, flush=True)
        return result

    with ThreadPoolExecutor(max_workers=3) as pool:
        results = list(pool.map(run, [r for r in rows if dev.b0.clip_name(r) in targets]))
    if sorted(r["clip"] for r in results) != sorted(targets):
        raise ValueError("Clip mismatch")
    (args.out/"summary.json").write_text(json.dumps(results, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
