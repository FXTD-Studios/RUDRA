"""6 Dec 2026: Tears of Steel into the 1.5 training mix through pipeline/ingest_fxtd_footage.py."""
from pathlib import Path

import numpy as np

from pipeline import ingest_fxtd_footage as fx
from pipeline.licences import classify


def test_the_licence_is_cc_by_3_and_commercial():
    r = classify({"hdr_path": r"G:\datasets\corpora\rudra_1_5_mix2\tears_of_steel\hdr\x.png"})
    assert r["source"] == "tears_of_steel" and r["commercial_ok"] is True and "CC BY 3.0" in r["licence"]
    assert "never published" in r["licence"]


def test_rec709_primaries_map_white_to_white_in_bt2020():
    m = fx.camera_to_rec2020("rec709")
    assert np.allclose(m @ np.ones(3), np.ones(3), atol=1e-4)          # D65 white stays white
    assert np.allclose(m.sum(1), 1.0, atol=1e-4)
    assert (m[:, 0] > 0).all() and m[0, 0] < 1.0                       # Rec.709 red sits inside BT.2020


def test_one_take_is_one_shot(tmp_path: Path):
    for take in ("01_1a", "02_3d"):
        (tmp_path / take).mkdir()
        for f in range(0, 120, 12):
            (tmp_path / take / f"{take}_{f:05d}.exr").write_bytes(b"")
    shots = fx.plan_source("tears_of_steel", fx.SOURCES["tears_of_steel"], tmp_path, 4)
    assert sorted(shots) == ["01_1a", "02_3d"]
    assert all(len(v) == 4 and v[0]["shot_frames"] == 10 for v in shots.values())
    assert fx.SOURCES["tears_of_steel"]["licence_source"] == "tears_of_steel"
    assert "tears_of_steel" not in fx.DEFAULT_SOURCES
