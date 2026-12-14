"""CMP prepare: which competitor scene a rendered clip belongs to."""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "cmp"))
import prepare as P  # noqa: E402


def test_a_clip_belongs_to_the_longest_scene_it_starts_with():
    scenes = ["DayEnvironmentHDRI001", "DayEnvironmentHDRI0011", "NightSkyHDRI012"]
    assert P.scene_of({"scene_id": "DayEnvironmentHDRI001_c0"}, scenes) == "DayEnvironmentHDRI001"
    assert P.scene_of({"scene_id": "DayEnvironmentHDRI0011_c1"}, scenes) == "DayEnvironmentHDRI0011"
    assert P.scene_of({"scene_id": "moves/NightSkyHDRI012_c0"}, scenes) == "NightSkyHDRI012"
    assert P.scene_of({"scene_id": "DayEnvironmentHDRI002_c0"}, scenes) is None
    assert P.scene_of({"scene_id": "tif:DayEnvironmentHDRI001"}, scenes) == "DayEnvironmentHDRI001"   # as the render names it
    assert P.scene_of({"scene_id": "tif:DayEnvironmentHDRI0012"}, scenes) is None
