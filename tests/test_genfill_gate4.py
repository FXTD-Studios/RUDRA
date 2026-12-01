"""AI fill v6 gate part (4) (tools/genfill_gate4.py): the plumbing on a tiny random Wan and synthetic frames.
Registration: configs/experiments/step11_ai_fill_v6_1_5.json (amendment_2026_12_01_gate4)."""
import json
import sys
from pathlib import Path

import numpy as np
import pytest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
pytest.importorskip("diffusers")
pytest.importorskip("OpenEXR")
pytest.importorskip("PyOpenColorIO")
cv2 = pytest.importorskip("cv2")

H, W = 64, 96


def _frame(path: Path, shift: int):
    c = np.full((H, W, 3), 80, np.uint8)
    c[:, :48] = 60
    c[8:28, 20 + shift:44 + shift] = 255                 # a clipped block, 480 px
    cv2.imwrite(str(path), c[..., ::-1])
    return c


def _setup(tmp_path, monkeypatch):
    import genfill_gate4 as g4
    import step10_baselines as s10
    from genfill_tiny import tiny_fill
    from rudra.genfill.model import WanFill
    d = tmp_path / "set"
    d.mkdir()
    items, sdr = [], {}
    for k, shot in enumerate(("m:A", "m:B")):
        p = d / f"mer_{k}.png"
        sdr[str(p)] = _frame(p, k)
        items.append({"kind": "meridian", "shot": shot, "asset_id": f"mer_{k}", "sdr_path": str(p), "hdr_path": str(p)})
    clip = []
    for t in range(9):
        p = d / f"mov_{t}.png"
        sdr[str(p)] = _frame(p, t)
        clip.append(str(p))
    items.append({"kind": "moves", "shot": "tif:x:0-8:1", "asset_id": str(d / "mov_4"), "sdr_path": clip[4],
                  "hdr_path": clip[4], "frame": 4})
    items.append({"kind": "meridian", "shot": "m:C", "asset_id": "dark", "sdr_path": str(d / "dark.png"), "hdr_path": ""})
    cv2.imwrite(str(d / "dark.png"), np.full((H, W, 3), 70, np.uint8))     # no clipped pixel: not selected
    man = d / "moves.jsonl"
    man.write_text(json.dumps({"clip_id": "tif:x:0-8:1", "sdr_frames": clip}) + "\n")
    setf = d / "set.json"
    setf.write_text(json.dumps({"inputs": {"moves_video_manifest": str(man)}, "items": items}))

    def read(it):
        c = cv2.imread(it["sdr_path"])[..., ::-1].astype(np.float32) / 255.0
        true = s10.analytic(c, True) * np.where(c.max(-1, keepdims=True) >= 250 / 255, 3.0, 1.0)   # brighter highlights
        return c, true.astype(np.float32)
    monkeypatch.setattr(s10, "SET", setf)
    monkeypatch.setattr(s10, "items", lambda: items)
    monkeypatch.setattr(s10, "read", read)
    monkeypatch.setattr(WanFill, "load", classmethod(lambda cls, *a, **k: tiny_fill()))
    lora = tmp_path / "lora" / "rudra_genfill.safetensors"
    lora.parent.mkdir()
    lora.write_bytes(b"not read: the tiny model stands in")
    return g4, lora


def test_gate4_scores_the_clipped_frames_resumes_and_refuses_another_run(tmp_path, monkeypatch):
    g4, lora = _setup(tmp_path, monkeypatch)
    out = tmp_path / "gate4"
    args = ["--lora", str(lora), "--out", str(out), "--steps", "2", "--solver", "euler", "--preroll", "8", "--fast-low",
            "--device", "cpu"]
    assert g4.main(args) == 0
    sel = json.loads((out / "selection.json").read_text())
    assert sorted(x["asset_id"] for x in sel) == sorted(["mer_0", "mer_1", str(tmp_path / "set" / "mov_4")])
    rows = [json.loads(l) for l in (out / "rows.jsonl").read_text().splitlines()]
    assert len(rows) == 3 and all("filled" in r and "master" in r for r in rows)
    assert all(np.isfinite(r["filled"]["pu_-3ev"]) and r["region_px"] >= g4.MIN_REGION_PX for r in rows)
    rep = json.loads((out / "report.json").read_text())
    assert rep["complete"] and rep["kinds"]["meridian"]["frames"] == 2 and rep["kinds"]["meridian"]["gate"] in ("PASS", "FAIL")
    assert rep["verdict"] == rep["kinds"]["meridian"]["gate"] and rep["kinds"]["moves"]["gate"].startswith("reported")
    assert rep["run"]["steps"] == 2 and rep["run"]["solver"] == "euler" and rep["run"]["fast_low"] is True
    assert not (out / "work").exists() or not any((out / "work").iterdir())          # work removed once scored
    assert g4.main(args) == 0                                                         # resumed: nothing new
    assert len((out / "rows.jsonl").read_text().splitlines()) == 3
    with pytest.raises(SystemExit):                                                   # another run in the same folder
        g4.main(args[:4] + ["--steps", "3"] + args[6:])


def test_the_master_is_the_1_5_analytic_route_in_acescg():
    import genfill_gate4 as g4
    import step10_baselines as s10
    c = np.array([[[0, 0, 0], [128, 128, 128], [255, 255, 255], [255, 200, 30]]], np.uint8)
    back = g4.nits(g4.master_ap1(c))
    assert np.allclose(back, np.maximum(s10.analytic(c.astype(np.float32) / 255.0, True), 0), rtol=1e-4, atol=1e-4)
    assert np.allclose(g4.master_ap1(c)[0, 1], g4.master_ap1(c)[0, 1].mean(), atol=1e-4)   # neutral stays neutral
