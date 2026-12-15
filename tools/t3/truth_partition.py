"""G02. Partition the original clipped comparisons without changing the meter."""
import argparse
import json
from pathlib import Path

import cv2
import numpy as np

from tools.t3 import smoothing_check as sc
from rudra.qa.hdr_qa import QaMeter, Encoding, _Hist, load_config


def masks(a, b, floor):
    # Both inputs are independent, co-timed HDR truth in linear Rec.709.
    valid = (np.isfinite(a) & np.isfinite(b) & (a >= 0) & (b >= 0)).all(axis=-1)
    d = np.abs(np.log2(np.maximum(a, floor)) - np.log2(np.maximum(b, floor)))
    quiet = valid & (d.max(axis=-1) <= .01)
    static = cv2.erode(quiet.astype(np.uint8), np.ones((3, 3), np.uint8),
                       borderType=cv2.BORDER_CONSTANT, borderValue=0).astype(bool)
    y1, y0 = a @ sc.W709, b @ sc.W709
    change = np.log2(np.maximum(y1, floor)) - np.log2(np.maximum(y0, floor))
    moving = valid & (np.abs(change) > .10) & ~static
    return {"static": static, "changing": moving, "unknown": ~(static | moving)}, change


def stats(hist, cfg):
    q = hist.quantile(.95)
    return {"pairs": hist.n, "p95": q, "result": "NOT_MEASURED" if hist.n < cfg["temporal_min_pixels"]
            else "FAIL" if q > cfg["flicker_still_p95_max_stops"] else "PASS"}


class Partition(QaMeter):
    def __init__(self, cuts=None):
        super().__init__(Encoding("rec2020", 1., "display"), load_config(None), None, cuts)
        self.groups = {k: _Hist() for k in ("static", "changing", "unknown")}
        self.residual = _Hist()
        self.truth = None

    def observe(self, rgb, codes, truth, floor, i):
        self.previous_truth, self.truth, self.floor = self.truth, truth, floor
        self.add(rgb, frame_number=i, source_codes=codes)

    def _bands(self, codes, pcodes, y, py, still_other):
        super()._bands(codes, pcodes, y, py, still_other)
        move = np.abs(codes.astype(np.int16)-pcodes.astype(np.int16)).max(2)
        selected = ((codes.max(2) >= self.cfg["band_lower_codes"]["clipped"]) &
                    (move <= self.cfg["still_codes_clipped"]) & (y > 0) & (py > 0))
        if not selected.any():
            return
        h, w = y.shape
        a, b = (cv2.resize(x, (w, h), interpolation=cv2.INTER_AREA)
                for x in (self.truth, self.previous_truth))
        parts, delta = masks(a, b, self.floor)
        for key, region in parts.items():
            use = selected & region
            diff = np.log2(y[use]) - np.log2(py[use])
            self.groups[key].add(np.abs(diff))
            if key == "changing":
                self.residual.add(np.abs(diff - delta[use]))

    def result(self):
        legacy = self.bands["clipped"]
        if sum(g.n for g in self.groups.values()) != legacy.n:
            raise ValueError("Clipped comparisons do not reconcile")
        return {"legacy": stats(legacy, self.cfg),
                **{k: stats(v, self.cfg) for k, v in self.groups.items()},
                "changing_residual_p95": self.residual.quantile(.95)}


def inputs(manifest):
    for line in manifest.read_text(encoding="utf8").splitlines():
        if not line.strip() or "tears" in line.lower():
            continue
        r = json.loads(line)
        if r["split"] == "val":
            yield r


def run(manifest, folder, output):
    from pipeline import hdr_io
    import master
    storage = hdr_io.HDRStorage.from_dict(json.loads((manifest.parent / "_ingest_config.json").read_bytes())["storage"])
    historical = {}
    with (folder / "smoothing_check.jsonl").open(encoding="utf8") as f:
        for line in f:
            if "tears" in line.lower():
                continue
            r = json.loads(line)
            if r["kind"] == "real" and r["variant"] == "shipped":
                historical[r["clip"]] = r
    clips = list(inputs(manifest))
    if len(clips) != 86 or {sc.sd.name_of(r) for r in clips} != set(historical):
        raise ValueError("Unexpected dev membership")
    with output.open("x", encoding="utf8") as log:
        for index, r in enumerate(clips):
            name = sc.sd.name_of(r)
            h, w = cv2.imread(r["sdr_frames"][0], cv2.IMREAD_UNCHANGED).shape[:2]
            light = master.decode_master(folder / (name + ".shipped.mkv"), w, h)
            meter = Partition()
            for i, (sp, tp, rgb) in enumerate(zip(r["sdr_frames"], r["hdr_frames"], light, strict=True)):
                codes = cv2.cvtColor(cv2.imread(sp, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB)
                raw = cv2.cvtColor(cv2.imread(tp, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB)
                truth = hdr_io.decode_hdr_u16(raw, storage)
                if truth.shape != rgb.shape or codes.shape != rgb.shape or Path(sp).stem != Path(tp).stem:
                    raise ValueError("Input alignment mismatch " + name)
                meter.observe(rgb.astype(np.float32), codes, truth, .005 / storage.diffuse_white_nits, i)
            result = meter.result()
            old = historical[name]
            actual = result["legacy"]
            q = actual["p95"]
            if (None if q is None else float(f"{q:.6g}")) != old["p95"]["clipped"] or actual["result"] != old["verdict"]["clipped"]:
                raise ValueError(f"Original gate mismatch {name} {actual} {old['p95']}")
            log.write(json.dumps(dict(clip=name, **result)) + "\n")
            log.flush()
            print(index+1, name, flush=True)
            del light


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for arg in ("manifest", "folder", "output"):
        parser.add_argument(arg, type=Path)
    a = parser.parse_args()
    run(a.manifest, a.folder, a.output)
