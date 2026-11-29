"""1.5 Step 8: the data report gate and its content tags."""
from __future__ import annotations

import json
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from pipeline import content_tags, data_report  # noqa: E402


def _frame(base=120, h=144, w=256):
    rng = np.random.default_rng(0)
    return np.clip(base + rng.normal(0, 18, (h, w, 3)), 0, 255).astype(np.uint8)


def test_night_sky_lamps_windows_by_their_rules():
    night = _frame(25)
    t = content_tags.tag_frame(night)
    assert t["night"] and not t["sky"] and not t["windows"]
    sky = _frame(70)
    sky[:48] = (200, 215, 245)                       # a smooth blue top over a darker ground
    t = content_tags.tag_frame(sky)
    assert t["sky"] and not t["night"]
    wall = np.full((144, 256, 3), 225, np.uint8)     # a white wall: bright top, bright bottom, not a sky
    assert not content_tags.tag_frame(wall)["sky"]
    lamps = _frame(30)
    for x in (40, 120, 200):
        lamps[60:64, x:x + 4] = 255                  # three small sources in the dark
    t = content_tags.tag_frame(lamps)
    assert t["lamps"] and t["lamp_areas"] == 3
    day = _frame(150)
    day[60:64, 40:44] = 255                          # a glint in daylight is not a lamp
    assert not content_tags.tag_frame(day)["lamps"]
    room = _frame(90)
    room[40:100, 90:160] = 255                       # a clipped opening framed darker
    assert content_tags.tag_frame(room)["windows"]
    sun_sky = _frame(90)
    sun_sky[0:40, :] = 255                           # clipped sky across the top edge: not a window
    assert not content_tags.tag_frame(sun_sky)["windows"]
    assert content_tags.tag_frame(room)["faces"] in (None, False)


def _rows(tmp: Path):
    import cv2
    rows = []
    for shot in range(4):
        for f in range(3):
            p = tmp / f"s{shot}_{f}.png"
            img = _frame(25 if shot == 0 else 120)
            cv2.imwrite(str(p), img)
            rows.append({"asset_id": p.stem, "scene_id": f"scene{shot // 2}", "source_take": f"t{shot}",
                         "sdr_path": str(p), "is_video": shot < 2, "frame_index": 100 + 10 * f, "fps": 25,
                         "split": "train", "sdr_curve": "hable" if shot == 3 else None,
                         "sdr_render": {"render_version": "mix:v2", "path": ["bt2390", "lut:k1s1", "aces2", None][shot]}
                         if shot < 3 else {"render_version": "mix:v1", "curve": "hable"},
                         "camera": "ARRI ALEXA (LogC3)" if shot == 1 else "", "peak_nits": 500})
    m = tmp / "m.jsonl"
    m.write_text("\n".join(json.dumps(r) for r in rows) + "\n")
    return m


def test_the_report_counts_shots_hours_paths_and_gates(tmp_path):
    m = _rows(tmp_path)
    cache = tmp_path / "tags.jsonl"
    rc = data_report.main([str(m), "--tags-cache", str(cache), "--frames-per-shot", "2",
                           "--json", str(tmp_path / "r.json"), "--report", str(tmp_path / "r.md")])
    out = json.loads((tmp_path / "r.json").read_text())["summary"]
    assert out["records"] == 12 and out["shots"] == 4 and out["scenes"] == 2   # takes are shots
    assert out["video_shots"] == 2
    assert abs(out["video_hours"] - 2 * 21 / 25 / 3600) < 1e-9                 # frames 100..120 at 25 fps
    assert abs(out["real_path_share"] - 0.75) < 1e-9                           # bt2390, lut, aces2 real; hable not
    assert out["cameras"]["ARRI ALEXA"] == 3
    assert out["tagged_frames"] == 8 and out["content"]["night"]["shots"] == 1
    assert rc == 0                                                             # no gate: nothing to fail
    assert len(cache.read_text().splitlines()) == 8
    data_report.main([str(m), "--tags-cache", str(cache), "--frames-per-shot", "2", "--json", str(tmp_path / "r2.json")])
    assert len(cache.read_text().splitlines()) == 8                            # cached: nothing tagged again
    gate = tmp_path / "g.json"
    gate.write_text(json.dumps({"min_shots": 4, "min_video_shots": 3, "max_single_curve_record_share": 0.5,
                                "min_content_shot_share": {"night": 0.2}}))
    rc = data_report.main([str(m), "--tags-cache", str(cache), "--gate", str(gate), "--report", str(tmp_path / "g.md")])
    text = (tmp_path / "g.md").read_text()
    assert rc == 1 and "**Gate: NOT YET** (3 of 4)" in text and "| video shots | FAIL |" in text


def test_paths_are_remapped_for_another_machine():
    assert data_report.remap("G:\\datasets\\x\\a.png", [("G:\\datasets\\", "/mnt/d/")]) == "/mnt/d/x/a.png"
    assert data_report.remap("H:\\a.png", [("G:\\", "/mnt/g/")]) == "H:/a.png"
