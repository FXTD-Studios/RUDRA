"""Locate shadow fluctuations on the registered development renders in absolute nits."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import sys

import cv2
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.t3 import g02_dev48 as dev
from rudra.qa.hdr_qa import Encoding, QaMeter, load_config


class ShadowDetail(QaMeter):
    def __init__(self):
        super().__init__(Encoding("rec2020", 1.0, "display"), load_config(None), None)
        self.pairs = 0
        self.failures = []

    def _bands(self, codes, pcodes, y, py, still_other):
        super()._bands(codes, pcodes, y, py, still_other)
        lo = self.cfg["band_lower_codes"]
        top = codes.max(axis=2)
        mask = (top >= lo["shadows"]) & (top < lo["midtones"]) & still_other & (y > 0) & (py > 0)
        a, b = y[mask], py[mask]
        self.pairs += len(a)
        bad = np.abs(np.log2(a) - np.log2(b)) > 0.10
        self.failures.append(np.stack([top[mask][bad], np.maximum(a,b)[bad], np.abs(a-b)[bad]], axis=1))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    targets = json.loads((args.base/"g02_phase_a_clips.json").read_text())["fail"]
    rows = dev.all_clips(args.base/"phase_a_manifest.jsonl")
    expected = {r["clip"]:r for r in map(json.loads,(args.base/"g02_dev48_scores.jsonl").read_text().splitlines())
                if r.get("variant") == "shipped" and r.get("fps") == 24}
    lut = dev.b0.pq_to_nits(np.arange(65536, dtype=np.float64)/65535.0).astype(np.float32)

    def inspect(row):
        name = dev.b0.clip_name(row)
        raw = dev.decode_codes(args.base/f"{name}.24.shipped.master.mkv",1280,720)
        meter = ShadowDetail()
        for i, (path, frame) in enumerate(zip(row["sdr_frames"], raw, strict=True)):
            src = cv2.cvtColor(cv2.imread(path, cv2.IMREAD_UNCHANGED)[...,:3],cv2.COLOR_BGR2RGB)
            meter.add(lut[frame], frame_number=i, source_codes=src)
        qa = meter.report()
        p95 = dev.b0m.band_p95(qa)["shadows"]
        if p95 != expected[name]["p95"]["shadows"]:
            raise ValueError((name, p95))
        codes, hi, delta = np.concatenate(meter.failures).T
        result = dict(clip=name, p95=p95, pairs=meter.pairs, above_limit=len(hi),
                      max_code_7_or_less=int((codes <= 7).sum()), both_under_001_nit=int((hi < .01).sum()),
                      both_under_01_nit=int((hi < .1).sum()), median_abs_nits=float(np.median(delta)),
                      p95_abs_nits=float(np.quantile(delta, .95)))
        print(result,flush=True)
        return result

    with ThreadPoolExecutor(max_workers=3) as pool:
        results = list(pool.map(inspect, [r for r in rows if dev.b0.clip_name(r) in targets]))
    if sorted(r["clip"] for r in results) != sorted(targets):
        raise ValueError("Missing or duplicated G02 clip")
    args.output.write_text(json.dumps(results, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
