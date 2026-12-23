"""Diagnostic comparison of the legacy still mask to what native video decoded."""
import argparse
import json
from pathlib import Path
import subprocess

import cv2
import numpy as np

from tools.t3.truth_partition import sc, masks, stats, inputs, QaMeter, Encoding, load_config, _Hist
from pipeline import hdr_io

MANIFEST = Path("G:/datasets/corpora/rudra_1_5_mix2/moves/video_manifest_split.jsonl")
FOLDER = Path("G:/datasets/t3_smoothing_check")


def partitions(current, previous, size):
    delta = cv2.absdiff(current, previous).max(axis=2)
    def all_within(limit):
        return cv2.resize((delta <= limit).astype(np.float32), size, interpolation=cv2.INTER_AREA) >= 1-1e-6
    same, small = all_within(0), all_within(257)
    return {"identical": same, "within_one": small & ~same, "over_one": ~small}


def decoded(src, shape):
    vf = "zscale=matrixin=709:rangein=limited:matrix=gbr:range=full,format=gbrp16le,format=rgb48le"
    raw = subprocess.check_output(["ffmpeg", "-hide_banner", "-v", "error", "-xerror", "-nostdin",
                                   "-noautorotate", "-i", str(src), "-map", "0:v:0", "-vf", vf,
                                   "-fps_mode", "passthrough", "-pix_fmt", "rgb48le", "-f", "rawvideo", "pipe:1"],
                                  env=sc.b0.cli_env(), timeout=90)
    return np.frombuffer(raw, "<u2").reshape(shape)


class Shadow(QaMeter):
    def __init__(self, floor):
        super().__init__(Encoding("rec2020", 1., "display"), load_config(None), None, None)
        self.floor = floor
        self.prev_rgb = self.prev_truth = None
        self.hist = {k: _Hist() for k in ("identical", "within_one", "over_one", "truth_static", "both", "all")}
        self.tails = dict.fromkeys(self.hist, 0)

    def observe(self, light, codes, actual, truth, i):
        self.actual, self.truth = actual, truth
        self.add(light, source_codes=codes, frame_number=i)
        self.prev_rgb, self.prev_truth = actual, truth

    def _bands(self, codes, pcodes, y, py, still_other):
        super()._bands(codes, pcodes, y, py, still_other)
        top = codes.max(2)
        lo = self.cfg["band_lower_codes"]
        selected = (top >= lo["shadows"]) & (top < lo["midtones"]) & still_other & (y > 0) & (py > 0)
        if not selected.any():
            return
        size = y.shape[::-1]
        regions = partitions(self.actual, self.prev_rgb, size)
        a, b = (cv2.resize(x, size, interpolation=cv2.INTER_AREA) for x in (self.truth, self.prev_truth))
        regions["truth_static"] = masks(a, b, self.floor)[0]["static"]
        regions["both"] = regions["truth_static"] & regions["identical"]
        regions["all"] = selected
        delta = np.abs(np.log2(y[selected])-np.log2(py[selected]))
        for label, region in regions.items():
            values = delta[region[selected]]
            self.hist[label].add(values)
            self.tails[label] += int(np.count_nonzero(values > .10))

    def result(self):
        parts = ("identical", "within_one", "over_one")
        if (not np.array_equal(sum(self.hist[k].hist for k in parts), self.bands["shadows"].hist)
                or sum(self.tails[k] for k in parts) != self.tails["all"]):
            raise ValueError("Legacy partition mismatch")
        return {k: dict(**stats(h, self.cfg), tail=self.tails[k]) for k, h in self.hist.items()}


def selection():
    records = {}
    for line in (FOLDER/"smoothing_check.jsonl").read_bytes().splitlines():
        if b"tears" in line.lower():
            continue
        r = json.loads(line)
        if r["kind"] == "real" and r["variant"] == "shipped":
            records[r["clip"]] = r
    clips = {sc.sd.name_of(r): r for r in inputs(MANIFEST)}
    if len(clips) != 86 or set(clips) != set(records):
        raise ValueError("Unexpected membership")
    ranked = sorted(clips, key=lambda k: (records[k]["p95"]["shadows"] or 0, k), reverse=True)
    scenes = {clips[k]["scene_id"] for k in ranked[:10]}
    return [(k, clips[k], records[k]) for k in ranked if clips[k]["scene_id"] in scenes]


def run(out):
    import master
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    with out.open("x") as log:
        for name, row, old in selection():
            h, w = cv2.imread(row["sdr_frames"][0], cv2.IMREAD_UNCHANGED).shape[:2]
            light = master.decode_master(FOLDER/(name+".shipped.mkv"), w, h)
            actual = decoded(FOLDER/(name+".sdr.mkv"), light.shape)
            meter = Shadow(.005/storage.diffuse_white_nits)
            for i, (sp, tp, rgb, code) in enumerate(zip(row["sdr_frames"], row["hdr_frames"], light, actual, strict=True)):
                if Path(sp).stem != Path(tp).stem:
                    raise ValueError("Misaligned source pair")
                src, raw = (cv2.cvtColor(cv2.imread(p, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB) for p in (sp, tp))
                truth = hdr_io.decode_hdr_u16(raw, storage)
                if src.shape != truth.shape or src.shape != rgb.shape:
                    raise ValueError("Dimension mismatch")
                meter.observe(rgb.astype(np.float32), src, code, truth, i)
            parts = meter.result()
            gate = parts["all"]
            q = gate["p95"]
            if ((None if q is None else float(f"{q:.6g}")) != old["p95"]["shadows"]
                    or gate["result"] != old["verdict"]["shadows"]):
                raise ValueError("Historical shadow mismatch "+name)
            log.write(json.dumps(dict(clip=name, **parts))+"\n")
            log.flush()
            print(name, gate, flush=True)
            del actual, light, meter


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    run(parser.parse_args().output)
