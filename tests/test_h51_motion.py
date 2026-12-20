import json

import numpy as np
import pytest

from tools.h0 import h50_report as report, h51_motion as model


@pytest.mark.parametrize("dy,dx", [(0, 3), (-2, -2), (4, 0), (1, -1)])
def test_reciprocal_translation(dy, dx):
    rng = np.random.default_rng(51)
    x = rng.uniform(10, 250, (32, 34)).astype(np.float32)
    y = np.roll(x, (dy, dx), (0, 1))
    quality = model.match(x, y)
    np.testing.assert_array_equal(quality[7:-7, 7:-7], 1)
    assert not quality[:3].any() and not quality[:, -3:].any()
    assert not model.match(x, x).any()


def test_no_motion_evidence_from_flat_flash_or_incomplete_patch():
    x = np.full((18, 19), 220, np.float32)
    assert not model.match(x, x + 3).any()
    assert not model.match(x[:6], x[:6]).any()
    with pytest.raises(ValueError):
        model.match(x, x.T)


def test_wrong_reverse_location_rejected():
    # Two equal source patches compete for one destination. The closest
    # displacement is visited first, so the more distant one must fail.
    x = np.zeros((23, 23), np.float32)
    y = x.copy()
    x[11, 7] = x[11, 14] = y[11, 11] = 220
    score = model.match(x, y)
    assert score[11, 7] == 0 and score[11, 14] == 1


def test_restore_budget_direction_threshold_and_ties():
    d = np.full((2, 100), .2)
    d[0, :3] = [.10, -.25, .3]
    local = np.full_like(d, .5)
    local[0, 1] = -.5
    local[0, 2] = -.5
    base = np.copysign(np.full_like(d, .09375), d)
    quality = np.ones_like(d)
    quality[0, 3] = 0
    mask = np.ones_like(d, bool)
    full = model.restore(d, base, local, mask, mask, quality, "track")
    assert full[0, 1] == -.25 and full[0, 4] == .2
    np.testing.assert_array_equal(full[0, [0, 2, 3]], base[0, [0, 2, 3]])
    sparse = model.restore(d, base, local, mask, mask, quality, "sparse")
    np.testing.assert_array_equal(np.flatnonzero(sparse != base), [1, 4])
    np.testing.assert_array_equal(model.restore(d, base, local, mask, ~mask, quality, "track"), base)


@pytest.mark.parametrize("mode", model.CANDIDATES)
def test_independent_shots_and_single_frame(mode):
    rng = np.random.default_rng(51)
    luma = rng.integers(244, 256, (21, 21, 3), dtype=np.uint16)
    c = np.stack([np.roll(luma, i, 1) for i in range(8)]) * 257
    light = rng.uniform(50, 900, c.shape)
    out = model.render(light, c, mode, (0, 4, 5))
    expected = np.concatenate([model.render(light[i:j], c[i:j], mode)
                               for i, j in ((0, 4), (4, 5), (5, 8))])
    np.testing.assert_array_equal(out, expected)
    np.testing.assert_array_equal(out[4], light[4])
    assert np.isfinite(out).all() and out.max() <= report.a.h.LIMIT
    with pytest.raises(ValueError):
        model.render(light, c, mode, (8,))
    with pytest.raises(ValueError):
        model.render(light, c, "unknown")


@pytest.mark.local_evidence("reports/h0/h51_motion/audit.json")
def test_saved_evidence_and_independent_clipped_checks():
    from tools.h0 import h51_audit
    folder = report.BASE / "h51_motion"
    saved = json.loads((folder / "audit.json").read_bytes())
    assert h51_audit.audit(folder) == saved
    assert saved["scenes"] == 121 and len(saved["known"]) == 5
    for group in (saved["views"], saved["long"]):
        for v in group.values():
            shipped = v["arms"]["shipped"]
            for arm in v["arms"].values():
                assert arm["absolute"] == (arm["p95"] <= .10)
                assert arm["relative"] == (arm["p95"] - shipped["p95"] <= .010000000001)
                assert arm["moving_high"] + arm["stable_high"] <= v["pairs"]


def test_improvement_on_failed_shipped_view_is_still_absolute_failure():
    from tools.h0 import h51_audit
    row = dict(fidelity={})
    for k in h51_audit.ARMS:
        row[k] = {"bands": {"clipped": dict(p95=.25 if k == "shipped" else .15,
                                             pairs=1000, result="FAIL")}}
        row["fidelity"][k] = {key: dict(high=100, pairs=500) for key in ("moving", "stable")}
    result = h51_audit.view(row)
    assert result["arms"]["track"]["relative"] and not result["arms"]["track"]["absolute"]
    row["track"]["bands"]["clipped"]["pairs"] = 1001
    with pytest.raises(ValueError):
        h51_audit.view(row)
