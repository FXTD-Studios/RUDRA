"""Checklist row 22: the cache tool (tools/row22_cache.py) on a tiny made-up corpus: training shots only, the held-out
and validation titles never read, anchors from every frame, at most three frames kept, 256 px wide."""
import importlib.util
import json
import sys
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
from pipeline.hdr_io import HDRStorage, encode_hdr_u16  # noqa: E402

spec = importlib.util.spec_from_file_location("row22_cache", REPO / "tools" / "row22_cache.py")
rc = importlib.util.module_from_spec(spec)
sys.modules["row22_cache"] = rc
spec.loader.exec_module(rc)


def _png(path: Path, lin: np.ndarray, st: HDRStorage):
    path.parent.mkdir(parents=True, exist_ok=True)
    code, _ = encode_hdr_u16(lin, st)
    cv2.imwrite(str(path), np.ascontiguousarray(code[..., ::-1]))


def _corpus(tmp: Path) -> Path:
    mix = tmp / "mix"
    st = HDRStorage(mode="log2_extended")
    rng = np.random.default_rng(1)
    for d in ("moves", "fxtd_camera", "tears_of_steel", "netflix", "stills"):
        (mix / d).mkdir(parents=True, exist_ok=True)
        (mix / d / "_ingest_config.json").write_text(json.dumps({"storage": st.as_dict()}))
    (mix / "_ingest_config.json").write_text(json.dumps({"storage": st.as_dict()}))
    def frame(d, name, peak):
        p = mix / d / "hdr" / f"{name}.png"
        _png(p, rng.uniform(0.0, peak, size=(36, 64, 3)).astype(np.float32), st)
        return str(p)
    clip = [frame("moves", f"c1_{i}", 4.0) for i in range(5)]
    (mix / "moves" / "video_manifest_split.jsonl").write_text(
        json.dumps({"clip_id": "pano_a:0001", "split": "train", "hdr_frames": clip, "sdr_frames": clip}) + "\n" +
        json.dumps({"clip_id": "pano_b:0002", "split": "test", "hdr_frames": clip, "sdr_frames": clip}) + "\n")
    rows = [{"scene_id": "s1", "shot": "a", "frame_index": i, "split": "train", "hdr_path": frame("fxtd_camera", f"f{i}", 8.0)}
            for i in (4, 0, 2)]
    (mix / "fxtd_camera" / "sdr_hdr_manifest.jsonl").write_text("".join(json.dumps(r) + "\n" for r in rows))
    (mix / "tears_of_steel" / "sdr_hdr_manifest.jsonl").write_text("")
    net = [{"title": "nocturne", "scene_id": "n1", "split": "train", "hdr_path": frame("netflix", "n1", 6.0)},
           {"title": "meridian", "scene_id": "m1", "split": "train", "hdr_path": frame("netflix", "m1", 6.0)},
           {"title": "Cosmos Laundromat", "scene_id": "c1", "split": "train", "hdr_path": frame("netflix", "c1", 6.0)}]
    (mix / "netflix_open_manifest.jsonl").write_text("".join(json.dumps(r) + "\n" for r in net))
    for n in ("sparks", "chimera", "chimera_more"):
        (mix / f"netflix_open_{n}_manifest.jsonl").write_text("")
    st_rows = [{"asset_id": f"still_{i}", "split": "train", "hdr_path": frame("stills", f"s{i}", 3.0)} for i in range(4)]
    (mix / "polyhaven_stills_manifest.jsonl").write_text("".join(json.dumps(r) + "\n" for r in st_rows))
    return mix


def test_the_cache_reads_training_shots_only(tmp_path, monkeypatch):
    mix = _corpus(tmp_path)
    monkeypatch.setattr(rc, "MIX", str(mix))
    monkeypatch.setattr(rc, "_free_gb", lambda p: 100.0)
    out = tmp_path / "cache"
    assert rc.main(["train", "--out", str(out), "--workers", "1", "--max-stills", "2"]) == 0
    idx = [json.loads(l) for f in out.glob("index_w*.jsonl") for l in f.read_text().splitlines() if l.strip()]
    shots = {r["shot"]: r for r in idx}
    assert set(shots) == {"moves:pano_a:0001", "fxtd::s1:a", "netflix:nocturne:n1:", *[k for k in shots if k.startswith("stills:")]}
    assert sum(k.startswith("stills:") for k in shots) == 2
    assert not any("meridian" in k or "cosmos" in k.lower() for k in shots)
    m = shots["moves:pano_a:0001"]
    assert m["frames_read"] == 5 and m["kept"] == 3 and len(m["anchors"]) == 3
    z = np.load(out / m["chunk"])
    arr = z[f"{m['key']}_f0"]
    assert arr.dtype == np.float16 and arr.shape[1] == 256 and arr.shape[2] == 3
    assert rc.main(["train", "--out", str(out), "--workers", "1", "--max-stills", "2"]) == 0   # resumes: nothing new
    assert sum(1 for f in out.glob("index_w*.jsonl") for l in f.read_text().splitlines() if l.strip()) == len(idx)


def test_frames_kept_are_spread_over_the_shot():
    assert rc.spread(1) == [0] and rc.spread(3) == [0, 1, 2] and rc.spread(9) == [0, 4, 8]
