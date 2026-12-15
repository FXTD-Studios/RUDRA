import io
import json
import os

import numpy as np
import pytest

from tools.g13.paired_delivery import chart, compare, d, pair, patches, stable_neighbours, subset


def test_chart_detects_pulse_and_frozen_fade():
    y = chart().astype(float) @ d.W
    assert all(p["result"] == "PASS" for p in patches(y, y))
    pulse = y.copy()
    pulse[1::2] *= 2**.2
    assert all(p["still"] > .1 for p in patches(y, pulse))
    frozen = np.broadcast_to(y[:1], y.shape)
    assert all(p["step"] > .1 for p in patches(y, frozen))
    score = compare(y, frozen)
    assert score["changing"] == score["suppressed"] > 0


def test_equal_luma_colour_change_removed_only_from_secondary_mask():
    rgb = np.ones((2, 64, 64, 3))
    rgb[1, 20, 20] += [.2, -.2*d.W[0]/d.W[1], 0]
    y = rgb @ d.W
    mask = stable_neighbours(rgb, y)
    assert compare(y, y)["still"] == 4096
    assert mask.sum() == 62**2 - 9
    assert not mask[0, 19:22, 19:22].any()
    assert subset(mask, y)["result"] == "PASS"
    assert subset(mask[:, :5], y[:, :5])["result"] == "NOT_MEASURED"
    y[1] *= 2**.2
    assert subset(mask, y)["result"] == "FAIL"


@pytest.mark.skipif(not os.getenv("RUDRA_NATIVE_QA"), reason="requires native deliver, ffmpeg and ffprobe")
def test_paired_colour_fade(tmp_path, monkeypatch):
    monkeypatch.setattr(d, "FF", "ffmpeg")
    log = io.StringIO()
    pair(os.environ["RUDRA_NATIVE_QA"], tmp_path, "fade", chart(), log)
    rows = [json.loads(line) for line in log.getvalue().splitlines()]
    assert [row["target"] for row in rows] == ["hdr10", "hlg"]
    for row in rows:
        assert len(row["patches"]) == 12
        assert row["result"] == "PASS", row
