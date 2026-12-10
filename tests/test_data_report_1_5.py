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
    assert rc == data_report.GATE_NOT_MET and "**Gate: NOT YET** (3 of 4)" in text and "| video shots | FAIL |" in text


def test_paths_are_remapped_for_another_machine():
    assert data_report.remap("G:\\datasets\\x\\a.png", [("G:\\datasets\\", "/mnt/d/")]) == "/mnt/d/x/a.png"
    assert data_report.remap("H:\\a.png", [("G:\\", "/mnt/g/")]) == "H:/a.png"


def test_scenes_are_capped_evenly_and_val_test_kept(tmp_path):
    from pipeline import cap_scenes
    rows = []
    for s, n in (("big", 60), ("a", 10), ("b", 10), ("c", 10)):
        rows += [{"asset_id": f"{s}{i}", "scene_id": s, "frame_index": i, "split": "train"} for i in range(n)]
    rows += [{"asset_id": "v", "scene_id": "big", "frame_index": 999, "split": "val"}]
    out, st = cap_scenes.cap(rows, max_share=0.3)
    big = [r for r in out if r["scene_id"] == "big" and r["split"] == "train"]
    assert st["cap_per_scene"] == len(big) and len(big) / st["train_out"] <= 0.3
    assert big[0]["frame_index"] == 0 and big[-1]["frame_index"] == 59          # spread over the scene
    assert any(r["split"] == "val" for r in out)                                  # val untouched
    assert cap_scenes.cap_for_share([10, 10], 0.4) == 0                           # two scenes can't get under 40 %
    m = tmp_path / "m.jsonl"
    m.write_text("".join(json.dumps(r) + "\n" for r in rows))
    assert cap_scenes.main([str(m), "--out", str(tmp_path / "o.jsonl"), "--max-records", "5"]) == 0
    assert len((tmp_path / "o.jsonl").read_text().splitlines()) == 5 * 4 + 1


def test_video_manifests_count_their_frames_with_the_recipe_from_meta(tmp_path):
    import cv2
    (tmp_path / "sdr").mkdir()
    (tmp_path / "meta").mkdir()
    frames = []
    for i in range(4):
        p = tmp_path / "sdr" / f"tif_0000000_pano_{i:05d}.png"
        cv2.imwrite(str(p), _frame(120))
        (tmp_path / "meta" / f"{p.stem}.json").write_text(json.dumps(
            {"clip": 0, "sdr_render": {"render_version": "mix:v2", "path": "bt2390"}, "peak_nits": 900.0}))
        frames.append(str(p))
    m = tmp_path / "video.jsonl"
    m.write_text(json.dumps({"clip_id": "pano:0-2", "scene_id": "pano", "split": "train", "frame_numbers": [0, 1, 2],
                             "sdr_frames": frames[:3]}) + "\n" +
                 json.dumps({"clip_id": "pano:1-3", "scene_id": "pano", "split": "train", "frame_numbers": [1, 2, 3],
                             "sdr_frames": frames[1:]}) + "\n")
    rows = data_report.load([str(m)])
    assert len(rows) == 4                                   # overlapping clips: each frame once
    s = data_report.summarise(rows, {})
    assert s["curves"] == {"bt2390": 4} and s["real_path_share"] == 1.0 and s["video_shots"] == 1


def test_new_renders_of_held_out_scenes_keep_their_split(tmp_path):
    from pipeline import assign_splits
    assert assign_splits.scene_name("tif:lakeside_night_4k") == "lakeside_night"
    assert assign_splits.scene_name("G:/datasets/sources/polyhaven::lakeside_night_2k.exr") == "lakeside_night"
    assert assign_splits.scene_name("E:\\x\\Stuttgart\\bistro::bistro") == "bistro"
    ref = [{"scene_id": "G:/p/polyhaven::lakeside_night_2k", "split": "test"},
           {"scene_id": "G:/p/polyhaven::hospital_room_2k", "split": "val"},
           {"scene_id": "G:/p/polyhaven::field_2k", "split": "train"}]
    held = assign_splits.held_out(ref)
    rows = [{"scene_id": "tif:lakeside_night_4k"}, {"scene_id": "tif:hospital_room_4k"}, {"scene_id": "tif:field_4k"},
            {"scene_id": "tif:new_one_4k"}]
    out, st = assign_splits.assign(rows, held)
    assert [r["split"] for r in out] == ["test", "val", "train", "train"]
    import pytest
    with pytest.raises(SystemExit):
        assign_splits.held_out(ref + [{"scene_id": "x::lakeside_night_1k", "split": "val"}])


def test_netflix_fetch_takes_every_nth_frame_and_the_rest():
    from pipeline import fetch_netflix_open_1_5 as f
    keys = [(f"N/x_dovi_4000nit_{i:07d}.exr", 10) for i in range(0, 130)] + [("N/checksum.txt", 1)]
    frames, other = f.pick(keys, f.TITLES["nocturne"]["frame_re"], 60)
    assert [k[-11:-4] for k, _ in frames] == ["0000000", "0000060", "0000120"]
    assert other == [("N/checksum.txt", 1)]
    xml = (b'<ListBucketResult xmlns="http://s3.amazonaws.com/doc/2006-03-01/"><IsTruncated>false</IsTruncated>'
           b'<Contents><Key>a/b.tif</Key><Size>5</Size></Contents></ListBucketResult>')

    class R:
        def __enter__(self): return self
        def __exit__(self, *a): return False
        def read(self): return xml
    assert list(f.list_keys("a/", opener=lambda *a, **k: R())) == [("a/b.tif", 5)]


def test_clip_windows_of_one_sequence_are_one_take():
    # PR #109 review: overlapping windows of one sequence must not count as separate shots.
    from pipeline import data_report
    assert data_report.take_of("room:0-8:1") == data_report.take_of("room:1-9:1") == "room"
    assert data_report.take_of("tif:adams_place_bridge_4k:0-8:1") == "tif:adams_place_bridge_4k"
    assert data_report.take_of("pano:0-2") == "pano"
    assert data_report.take_of("") == ""


def test_content_is_not_judged_on_a_few_tagged_shots():
    from pipeline import data_report
    s = {"shots": 500, "tagged_shots": 1, "tag_errors": 0, "video_hours": 1.0, "video_shots": 200, "cameras": {}, "largest_scene_share": 0.0,
         "real_path_share": 1.0, "largest_curve_share": 0.1, "commercial_share": 1.0,
         "content": {"night": {"measured": True, "shot_share": 1.0}}}
    checks = data_report.gate(s, {"min_content_shot_share": {"night": 0.10}})
    assert checks == [("content: night", False, checks[0][2])] and "only 1 of 500 shots tagged" in checks[0][2]
    s["tagged_shots"] = 500
    assert data_report.gate(s, {"min_content_shot_share": {"night": 0.10}})[0][1] is True


def test_unreadable_sample_blocks_gate_even_when_all_shots_are_tagged(tmp_path):
    manifest = _rows(tmp_path)
    (tmp_path / "s0_0.png").unlink()
    gate = tmp_path / "gate.json"
    gate.write_text(json.dumps({"min_content_shot_share": {"night": 0.2}}))
    report = tmp_path / "report.json"
    rc = data_report.main([str(manifest), "--gate", str(gate), "--json", str(report),
                           "--frames-per-shot", "2"])
    summary = json.loads(report.read_text())["summary"]
    assert rc == data_report.GATE_NOT_MET
    assert summary["tagged_shots"] == summary["shots"] == 4
    assert summary["tag_errors"] == 1
    assert summary["content"]["night"]["shot_share"] == 0.25
