"""BM1 fresh panoramas: which file of a zip is the panorama, and which screen scores flag (tools/bm1/fresh_panoramas.py)."""
from __future__ import annotations

import io
import json
import sys
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "bm1"))
import fresh_panoramas as F  # noqa: E402


def test_the_panorama_is_the_largest_exr():
    names = [("DayEnvironmentHDRI001.png", 900), ("DayEnvironmentHDRI001_4K.exr", 50_000),
             ("tonemapped/preview.exr", 4_000), ("DayEnvironmentHDRI001.hdr", 60_000)]
    assert F.pick_exr(names) == "DayEnvironmentHDRI001_4K.exr"
    assert F.pick_exr([("a.png", 1)]) is None


def test_unpack_names_each_panorama_by_its_asset(tmp_path):
    zips = tmp_path / "zips"
    zips.mkdir()
    with zipfile.ZipFile(zips / "NightSkyHDRI001_4K.zip", "w") as z:
        z.writestr("NightSkyHDRI001_4K.exr", b"x" * 100)
        z.writestr("NightSkyHDRI001.jpg", b"y" * 10)
    assert F.unpack(zips, tmp_path / "out") == 0
    assert (tmp_path / "out" / "NightSkyHDRI001.exr").read_bytes() == b"x" * 100
    assert not list((tmp_path / "out").glob("*.part"))


def test_flags_are_pairs_at_or_above_the_threshold_nearest_first():
    scores = [{"fresh": "a", "known": "k1", "score": 0.97}, {"fresh": "a", "known": "k2", "score": 0.99},
              {"fresh": "a", "known": "k3", "score": 0.98}, {"fresh": "b", "known": "k1", "score": 0.5}]
    f = F.flagged(scores, 0.98)
    assert list(f) == ["a"]
    assert [r["known"] for r in f["a"]] == ["k2", "k3"]


def test_the_threshold_is_the_registered_one():
    assert json.loads(F.CONFIG.read_text(encoding="utf-8"))["screen"]["flag_threshold"] == 0.98
