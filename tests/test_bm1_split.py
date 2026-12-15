"""BM1 split: every scene in one split, the competitor quota by kind, and the same draw every time."""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "bm1"))
import split as S  # noqa: E402

SCENES = [f"DayEnvironmentHDRI{i:03d}" for i in range(30)] + [f"NightSkyHDRI{i:03d}" for i in range(5)] + \
         ["NightEnvironmentHDRI002", "NightEnvironmentHDRI008", "IndoorEnvironmentHDRI003", "IndoorEnvironmentHDRI004",
          "EveningSkyHDRI008A", "EveningEnvironmentHDRI001", "EveningEnvironmentHDRI002", "DaySkyHDRI068A", "DaySkyHDRI013A"]


def test_each_scene_once_and_the_quota():
    s = S.split(SCENES)
    assert sorted(s["competitor"] + s["test"]) == sorted(SCENES)
    assert not set(s["competitor"]) & set(s["test"])
    kinds = [S.kind(x) for x in s["competitor"]]
    assert {k: kinds.count(k) for k in S.QUOTA} == S.QUOTA


def test_the_draw_does_not_depend_on_order():
    assert S.split(SCENES) == S.split(list(reversed(SCENES)))
