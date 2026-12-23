"""Verify the stability result and the separate moving-HDR regression."""
import pytest

from tools.h0 import h33_motion as motion, h34_stabilize as trial, h35_peak as peak
from tools.h0.h34_stabilize import a, json, panel


@pytest.mark.local_evidence("reports/h0/h32_floor/result.json")
def test_protected_reference_partition():
    src=motion.BASE/"result.json"
    floor=json.loads(src.read_bytes())
    saved=json.loads((motion.BASE.parent/"h33_motion/result.json").read_bytes())
    assert saved["baseline"]==a.screen.digest(src)
    assert saved["registration"]==a.screen.digest(motion.REG)
    assert saved["views"].keys()==floor["views"].keys()
    for key,v in saved["views"].items():
        assert v["replay"]==floor["views"][key]["floor"]
        for k,x in v["fixed"].items():
            assert x==v["individual"][k]+v["propagated"][k]


@pytest.mark.local_evidence("reports/h0/h25_coordinate/result.json")
def test_stability_panel_and_motion_cost():
    meta=json.loads((panel.BASE/"result.json").read_bytes())
    old=list(map(json.loads,(panel.BASE/"rows.jsonl").read_text().splitlines()))
    for module,arms in ((trial,trial.ARMS),(peak,peak.VARIANTS)):
        folder=panel.BASE.parent/module.__name__.split(".")[-1]
        result=json.loads((folder/"result.json").read_bytes())
        assert result["registration"]==a.screen.digest(module.REG)
        assert result["manifest"]==meta["manifest"]
        assert result["baseline"]==meta["rows"]==a.screen.digest(panel.BASE/"rows.jsonl")
        assert result["rows"]==a.screen.digest(folder/"rows.jsonl")
        rows=list(map(json.loads,(folder/"rows.jsonl").read_text().splitlines()))
        assert all(result[k]==v for k,v in trial.report(rows,arms).items())
        for r,b in zip(rows,old,strict=True):
            assert r["clip"]==b["clip"] and r["n"]==b["n"]
            if r["n"]>=50:
                assert r["shipped"]==b["shipped"]
                if module is peak:
                    assert r["strict"]==b["strict"]
                    assert r["fidelity"]["strict"]==b["fidelity"]["strict"]
        old=rows
    assert result["measured"]==23 and not result["failed"]["rounded"]
    checks=[v for g in result["checks"].values() for v in g["rounded"]["checks"].values()]
    assert sum("motion" not in c["missing"] for c in checks)==36
    assert all(not c["failed"] for c in checks)
    totals=result["totals"]
    assert totals["rounded"]["stable"]["large"]<totals["shipped"]["stable"]["large"]
    assert totals["rounded"]["moving"]["large"]>totals["shipped"]["moving"]["large"]
