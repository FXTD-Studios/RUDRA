"""Ensure published comparisons use the same samples and unchanged H35 controls."""
import json

import pytest

from tools.h0 import h36_motion, h37_agreement, h38_strength
from tools.h0.h36_motion import a, BASE, trial


@pytest.mark.local_evidence("reports/h0/h36_motion/result.json", "reports/h0/h37_agreement/result.json", "reports/h0/h38_strength/result.json")
@pytest.mark.parametrize("stage",[h36_motion,h37_agreement,h38_strength])
def test_published_evidence(stage):
    folder=BASE.parent/stage.__name__.split(".")[-1]
    result=json.loads((folder/"result.json").read_bytes())
    source=json.loads((BASE/"result.json").read_bytes())
    assert result["rows"]==a.screen.digest(folder/"rows.jsonl")
    assert result["baseline"]==source["rows"]==a.screen.digest(BASE/"rows.jsonl")
    assert result["manifest"]==source["manifest"]
    assert result["registration"]==a.screen.digest(stage.REG)
    rows=list(map(json.loads,(folder/"rows.jsonl").read_text().splitlines()))
    old=map(json.loads,(BASE/"rows.jsonl").read_text().splitlines())
    for r,b in zip(rows,old,strict=True):
        assert r["clip"]==b["clip"] and r["n"]==b["n"]
        if r["n"]<50:
            continue
        for k in ("rounded","shipped"):
            assert r[k]==b[k]
            assert r["fidelity"][k]==b["fidelity"][k]
        for k in stage.ARMS:
            for band in ("stable","moving"):
                assert r["fidelity"][k][band]["pairs"]==b["fidelity"]["shipped"][band]["pairs"]
    assert result["measured"]==23
    assert all(result[k]==v for k,v in trial.report(rows,stage.ARMS).items())
    for k in stage.ARMS:
        views=[v for g in result["checks"].values() for v in g[k]["checks"].values()]
        assert sum("motion" not in v["missing"] for v in views)==36
