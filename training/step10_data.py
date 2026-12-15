"""1.5 Step 10: training windows from the mix:v2 corpus (G:/datasets/corpora/rudra_1_5_mix2), training split only.

Sources and what they give a time-aware model (30 Nov 2026):
  netflix_clips/video_manifest.jsonl Chimera + Sparks clips of 9 consecutive frames (P3 PQ masters -> 2020)
  moves/video_manifest_split.jsonl   832 train clips of 9 consecutive frames (Poly Haven camera moves) - temporal
  fxtd_camera/sdr_hdr_manifest.jsonl 10 frames per shot, 2-6 frames apart - temporal (irregular stride)
  netflix_open_manifest.jsonl        Nocturne train, sampled every 60th frame - stills (CC BY 4.0, LEGAL_QUESTIONS Q1)
  polyhaven_stills_manifest.jsonl    stills
A still is a window of one frame repeated. Each sample: WINDOW + 1 frames of SDR codes (two overlapping windows, for
the frame-to-frame loss), the HDR truth of the two centre frames in BT.2020 nits, put on the analytic route's exposure
(one gain from the first centre frame's mid-tones, codes 40-110, the scorer's rule), and whether the frames move.

The SDR codes are what the app reads: 8-bit display codes, read with Source = BT.1886 shoulder (the 1.5 default),
whatever OETF the recipe drew; each record's real encoding (pipeline/sdr_paths.sdr_encoding_of) is returned too, so it
can be reported per encoding, never trusted from the record's sdr_encoding field alone (PR #109 review).
"""
from __future__ import annotations

import json
import random
import sys
from collections import defaultdict
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from pipeline.hdr_io import HDRStorage, decode_hdr_u16  # noqa: E402
from training.step10_common import KNEE, WINDOW, window_of  # noqa: E402

M709_2020 = np.array([[0.6274, 0.3293, 0.0433], [0.0691, 0.9195, 0.0114], [0.0164, 0.0880, 0.8956]], np.float32)
W2020 = np.array([0.2627, 0.6780, 0.0593], np.float32)
MID = (40 / 255.0, 110 / 255.0)
SOURCE_WEIGHTS = {"moves": 0.35, "fxtd": 0.25, "netflix_clips": 0.15, "nocturne": 0.1, "stills": 0.15}  # amendment 2026-11-30


def remap(p: str, maps) -> str:
    s = str(p)
    for a, b in maps:
        if s.lower().startswith(a.lower()):
            return (b + s[len(a):]).replace("\\", "/")
    return s


_STORAGE: dict[str, HDRStorage] = {}


def storage(hdr_path: str) -> HDRStorage:
    d = Path(hdr_path).parent.parent
    key = str(d)
    if key not in _STORAGE:
        cfg = d / "_ingest_config.json"
        if not cfg.is_file():
            raise FileNotFoundError(f"no _ingest_config.json in {d}")
        _STORAGE[key] = HDRStorage.from_dict(json.loads(cfg.read_text(encoding="utf-8"))["storage"])
    return _STORAGE[key]


def sequences(root: Path, maps=(), split: str = "train") -> dict[str, list[list[dict]]]:
    """{source: [sequence of frames, ...]}; a frame is {sdr, hdr, rec2020, meta}."""
    out: dict[str, list[list[dict]]] = defaultdict(list)
    fr = lambda sdr, hdr, rec2020, meta=None: {"sdr": remap(sdr, maps), "hdr": remap(hdr, maps), "rec2020": rec2020,
                                               "meta": remap(meta, maps) if meta else None}
    for line in (root / "moves" / "video_manifest_split.jsonl").read_text(encoding="utf-8").splitlines():
        if line.strip():
            c = json.loads(line)
            if c.get("split") == split:
                out["moves"].append([fr(s, h, False) for s, h in zip(c["sdr_frames"], c["hdr_frames"])])
    shots = defaultdict(list)
    for line in (root / "fxtd_camera" / "sdr_hdr_manifest.jsonl").read_text(encoding="utf-8").splitlines():
        if line.strip():
            r = json.loads(line)
            if r.get("split") == split and not r.get("excluded"):
                shots[(r["scene_id"], r.get("shot"))].append(r)
    for rs in shots.values():
        rs.sort(key=lambda r: int(r.get("frame_index") or 0))
        out["fxtd"].append([fr(r["sdr_path"], r["hdr_path"], True) for r in rs])
    for line in (root / "netflix_open_manifest.jsonl").read_text(encoding="utf-8").splitlines():
        if line.strip():
            r = json.loads(line)
            if r.get("split") == split:
                out["nocturne" if r.get("title") == "nocturne" else "netflix_other"].append(
                    [fr(r["sdr_path"], r["hdr_path"], True, r.get("metadata_path"))])
    clips = root / "netflix_clips" / "video_manifest.jsonl"   # Chimera + Sparks, 9 consecutive frames (amendment 2026-11-30)
    if clips.is_file():
        for line in clips.read_text(encoding="utf-8").splitlines():
            if line.strip():
                c = json.loads(line)
                if c.get("split") == split:
                    out["netflix_clips"].append([fr(s, h, True) for s, h in zip(c["sdr_frames"], c["hdr_frames"])])
    for line in (root / "polyhaven_stills_manifest.jsonl").read_text(encoding="utf-8").splitlines():
        if line.strip():
            r = json.loads(line)
            if r.get("split") == split:
                out["stills"].append([fr(r["sdr_path"], r["hdr_path"], False, r.get("metadata_path"))])
    out.pop("netflix_other", None)   # Meridian is the test set: never here
    return dict(out)


def read_pair(f: dict) -> tuple[np.ndarray, np.ndarray]:
    sdr = cv2.imread(f["sdr"], cv2.IMREAD_COLOR)
    hdr = cv2.imread(f["hdr"], cv2.IMREAD_UNCHANGED)
    if sdr is None or hdr is None:
        raise FileNotFoundError(f["sdr"] if sdr is None else f["hdr"])
    codes = sdr[..., ::-1].astype(np.float32) / 255.0
    lin = decode_hdr_u16(hdr[..., ::-1], storage(f["hdr"])).astype(np.float32)
    if not f["rec2020"]:
        lin = lin @ M709_2020.T
    if lin.shape[:2] != codes.shape[:2]:
        lin = cv2.resize(lin, (codes.shape[1], codes.shape[0]), interpolation=cv2.INTER_AREA)
    return codes, np.maximum(lin, 0.0)


def read_codes(f: dict) -> np.ndarray:
    sdr = cv2.imread(f["sdr"], cv2.IMREAD_COLOR)
    if sdr is None:
        raise FileNotFoundError(f["sdr"])
    return sdr[..., ::-1].astype(np.float32) / 255.0


def exposure(codes: np.ndarray, lin: np.ndarray) -> float | None:
    """The gain (truth units -> nits) that puts the truth on the analytic route's exposure: mid-tone medians, as the
    scorer fits. It includes the analytic route's 203-nit white, so truth * gain is in nits."""
    c = codes[::4, ::4]
    t = lin[::4, ::4] @ W2020
    m = c.max(-1)
    mid = (m >= MID[0]) & (m <= MID[1]) & (t > 0)
    if mid.sum() < 50:
        return None
    base = (np.power(c, 2.4) @ M709_2020.T @ W2020) * 203.0
    ok = mid & (base > 0)
    return float(2 ** (np.median(np.log2(base[ok])) - np.median(np.log2(t[ok]))))


def exposure_quarter(codes_q: np.ndarray, lin_q: np.ndarray) -> float | None:
    """exposure() on arrays already at a quarter of the SDR's size (what exposure() samples with [::4, ::4])."""
    t = lin_q @ W2020
    m = codes_q.max(-1)
    mid = (m >= MID[0]) & (m <= MID[1]) & (t > 0)
    if mid.sum() < 50:
        return None
    base = (np.power(codes_q, 2.4) @ M709_2020.T @ W2020) * 203.0
    ok = mid & (base > 0)
    return float(2 ** (np.median(np.log2(base[ok])) - np.median(np.log2(t[ok]))))


class Step10Windows:
    """Random training samples (torch-free; train_step10.py makes tensors). index is ignored: every call draws."""

    def __init__(self, root: str | Path, maps=(), crop: int = 256, seed: int = 0, split: str = "train",
                 weights: dict | None = None, min_clipped: float = 0.002):
        self.seqs = sequences(Path(root), maps, split)
        self.weights = {k: v for k, v in (weights or SOURCE_WEIGHTS).items() if self.seqs.get(k)}
        self.crop, self.rng, self.min_clipped = crop, random.Random(seed), min_clipped

    def counts(self) -> dict:
        return {k: (len(v), sum(len(s) for s in v)) for k, v in self.seqs.items()}

    def draw(self, tries: int = 20) -> dict:
        return self.draw_many(1, tries)[0]

    def draw_many(self, k: int = 4, tries: int = 20, codes_u8: bool = False) -> list[dict]:
        """k crops from one window of frames (amendment 2026-12-01, after the smoke run: 3.4 s a step at batch 4 was
        the loader decoding whole 4K frames, 8 per sample, in float64). Each file is read once per window; the HDR is
        decoded only inside each crop (then brought to the SDR's size); the exposure is fitted on the frame at a
        quarter of the SDR's size (nearest samples of the HDR codes, the same mid-tone median rule). The crops follow
        the same rules as before (3 in 4 holding highlights above the knee when there are any; a flip each).
        codes_u8: the codes as the 8-bit values they are (uint8), for a caller that buffers many crops."""
        for _ in range(tries):
            src = self.rng.choices(list(self.weights), weights=list(self.weights.values()))[0]
            seq = self.rng.choice(self.seqs[src])
            t = self.rng.randrange(len(seq))
            frames = window_of(seq, t, WINDOW) + [window_of(seq, t + 1 if t + 1 < len(seq) else t, WINDOW)[-1]]
            c0, c1 = WINDOW // 2, WINDOW // 2 + 1
            try:
                sdr: dict[str, np.ndarray] = {}
                for f in frames:   # a still repeats one frame: read once
                    if f["sdr"] not in sdr:
                        im = cv2.imread(f["sdr"], cv2.IMREAD_COLOR)
                        if im is None:
                            raise FileNotFoundError(f["sdr"])
                        sdr[f["sdr"]] = im[..., ::-1]
                hdr: dict[str, np.ndarray] = {}
                for f in (frames[c0], frames[c1]):
                    if f["hdr"] not in hdr:
                        im = cv2.imread(f["hdr"], cv2.IMREAD_UNCHANGED)
                        if im is None:
                            raise FileNotFoundError(f["hdr"])
                        hdr[f["hdr"]] = im[..., ::-1]
            except (FileNotFoundError, OSError):
                continue
            u8 = [sdr[f["sdr"]] for f in frames]
            h, w = u8[0].shape[:2]
            if any(a.shape[:2] != (h, w) for a in u8):
                continue
            fc = frames[c0]
            st = storage(fc["hdr"])

            def lin_of(f, raw):   # decoded scene-linear BT.2020 of a raw HDR array
                lin = decode_hdr_u16(raw, storage(f["hdr"])).astype(np.float32)
                return lin if f["rec2020"] else lin @ M709_2020.T

            codes_q = u8[c0][::4, ::4].astype(np.float32) / 255.0
            raw_q = cv2.resize(hdr[fc["hdr"]], (codes_q.shape[1], codes_q.shape[0]), interpolation=cv2.INTER_NEAREST)
            kx = exposure_quarter(codes_q, np.maximum(lin_of(fc, raw_q), 0.0))
            if kx is None:
                continue
            s = min(self.crop, h, w)
            out = []
            for _ in range(k):
                for _ in range(8):
                    y0, x0 = self.rng.randrange(h - s + 1), self.rng.randrange(w - s + 1)
                    above = (u8[c0][y0:y0 + s, x0:x0 + s].max(-1) > KNEE * 255.0).mean()
                    if above >= self.min_clipped or self.rng.random() < 0.25:
                        break
                flip = self.rng.random() < 0.5
                cut = lambda a: (a[:, ::-1] if flip else a).copy()
                codes = np.stack([cut(a[y0:y0 + s, x0:x0 + s]) if codes_u8 else
                                  cut(a[y0:y0 + s, x0:x0 + s].astype(np.float32) / 255.0) for a in u8])
                true = []
                for f in (frames[c0], frames[c1]):
                    raw = hdr[f["hdr"]]
                    H, W = raw.shape[:2]
                    ya, yb = int(round(y0 * H / h)), max(int(round((y0 + s) * H / h)), int(round(y0 * H / h)) + 1)
                    xa, xb = int(round(x0 * W / w)), max(int(round((x0 + s) * W / w)), int(round(x0 * W / w)) + 1)
                    lin = np.maximum(lin_of(f, raw[ya:yb, xa:xb]), 0.0)
                    if lin.shape[:2] != (s, s):
                        lin = cv2.resize(lin, (s, s), interpolation=cv2.INTER_AREA)
                    true.append(cut(lin))
                out.append({"codes": codes, "true": np.stack(true) * kx, "source": src, "moving": len(seq) > 1,
                            "exposure": kx})
            return out
        raise RuntimeError("no readable sample in 20 tries")
