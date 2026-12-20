"""Reconcile development measurements with their stored comparison arms."""
import json

import pytest

from tools.h0 import h42_error as diag, h43_assist as run

ROOT=diag.BASE.parent


def read(path):
    return json.loads(path.read_bytes())


@pytest.mark.local_evidence("reports/h0/h42_error/result.json")
def test_attribution_and_comparison():
    trace=read(ROOT/"h42_error/result.json")
    report=read(ROOT/"h43_assist/result.json")
    src=ROOT/"h43_assist/rows.jsonl"
    digest=run.a.screen.digest
    assert trace["baseline"]==digest(diag.BASE/"rows.jsonl")
    assert trace["registration"]==digest(diag.REG)
    assert report["registration"]==digest(run.REG) and report["rows"]==digest(src)
    assert report["baseline"]==digest(run.BASE/"rows.jsonl")
    rows=list(map(json.loads,src.read_text().splitlines()))
    seen=set()
    for r,b in zip(rows,map(json.loads,(diag.BASE/"rows.jsonl").read_text().splitlines()),strict=True):
        assert r["clip"]==b["clip"] and r["n"]==b["n"]
        if r["n"]<50:
            continue
        assert r["adjacent"]==b["adjacent"]
        assert r["fidelity"]["adjacent"]==b["fidelity"]["adjacent"]
        if r["adjacent"]["bands"]["clipped"]["result"]=="NOT_MEASURED":
            continue
        seen.add(r["clip"])
        v=trace["views"][r["clip"]]
        for name in ("categories","suppression"):
            for key,arm in (("before","shipped"),("after","adjacent")):
                total=sum(x[key] for x in v[name].values())
                assert abs(total-r["fidelity"][arm]["moving"]["absolute"])<1e-8
    assert seen==set(trace["views"]) and len(seen)==23
    assert all(report[k]==v for k,v in run.trial.report(rows,run.ARMS).items())


@pytest.mark.local_evidence("reports/h0/h42_error/long.json")
def test_long_control_replayed():
    old=read(ROOT/"h42_error/long.json")
    new=read(ROOT/"h43_assist/long.json")
    assert old["frames"]==new["frames"]==33
    assert len(old["rows"])==len(new["rows"])==2
    assert all(old[k]==new[k] for k in ("cli","source","manifest"))
    for r,b in zip(new["rows"],old["rows"],strict=True):
        assert r["clip"]==b["clip"]
        for k in ("shipped","adjacent"):
            assert r[k]==b[k] and r["fidelity"][k]==b["fidelity"][k]
        for k in run.ARMS[1:]:
            assert r["checks"][k]==run.a.h9_report.temporal(r["shipped"],r[k])
