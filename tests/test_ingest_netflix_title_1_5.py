"""pipeline/ingest_netflix_title_1_5.py: the frames picked, the shot lengths and the manifest (1.5 Step 19)."""
from __future__ import annotations

import json

import pytest

from pipeline import ingest_netflix_title_1_5 as ing


def test_one_frame_per_stride_window_and_a_missing_frame_moves_inside_its_window():
    assert ing.pick_frames(list(range(0, 100)), 30) == [0, 30, 60, 90]
    assert ing.pick_frames([0, 1, 2, 31, 32, 61, 95], 30) == [0, 31, 61, 95]
    # nothing in a window: that window is skipped, the next is not shifted
    assert ing.pick_frames([120, 121, 150, 151, 152, 200], 12) == [120, 150, 200]
    assert ing.pick_frames([], 12) == []


def test_inventory_takes_only_the_title_s_own_sequence(tmp_path):
    src = tmp_path / "sources" / "netflix_sparks"
    src.mkdir(parents=True)
    for n in range(0, 95):
        (src / f"SPARKS_P3_PQ_4000nit_{n:05d}.exr").write_bytes(b"x")
        (src / f"SPARKS_ACES_{n:05d}.exr").write_bytes(b"x")     # the ACES copy is not read
    out = ing.inventory("sparks", tmp_path / "sources", tmp_path / "mix")
    rows = [json.loads(l) for l in out.read_text().splitlines()]
    assert [r["frame_number"] for r in rows] == [0, 30, 60, 90]
    assert all("SPARKS_P3_PQ" in r["path"] and r["encoding_guess"] == "pq" and r["primaries"] == "p3d65"
               and r["is_sequence_member"] for r in rows)
    assert len({r["scene_id"] for r in rows}) == 1 and rows[0]["scene_id"].endswith("::SPARKS_P3_PQ_4000nit")


def test_the_manifest_is_per_shot_train_with_the_licence_and_drops_black_frames():
    inv = [{"path": f"G:/s/SPARKS_P3_PQ_4000nit_{n:05d}.exr", "shot": "SPARKS_P3_PQ_4000nit:0000" if n < 60 else
            "SPARKS_P3_PQ_4000nit:0001", "frame_number": n} for n in (0, 30, 60, 90)]
    idx = [{"asset_id": f"{i:07d}_SPARKS_P3_PQ_4000nit_{n:05d}", "scene_id": "G:/s::SPARKS_P3_PQ_4000nit",
            "source_take": r["shot"], "peak_nits": 0.5 if n == 90 else 800.0, "sdr_curve": "aces1"}
           for i, (n, r) in enumerate(zip((0, 30, 60, 90), inv))]
    rows, dropped = ing.build_manifest("sparks", idx, inv)
    assert dropped == 1 and len(rows) == 3
    assert {r["scene_id"] for r in rows} == {"netflix_open/SPARKS_P3_PQ_4000nit:0000", "netflix_open/SPARKS_P3_PQ_4000nit:0001"}
    assert all(r["split"] == "train" and r["title"] == "sparks" and r["commercial_ok"] and r["fps"] == 59.94 for r in rows)
    assert rows[0]["shot_frames"] == 60 and rows[2]["shot_frames"] == 60    # 0..30 +30; 60..90 +30
    assert rows[0]["scene_id_title"] == "G:/s::SPARKS_P3_PQ_4000nit"


def test_a_pair_with_no_shot_stops_the_manifest():
    with pytest.raises(SystemExit):
        ing.build_manifest("chimera", [{"asset_id": "0000000_x_00001", "scene_id": "s", "peak_nits": 100.0}], [])
