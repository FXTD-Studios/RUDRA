"""Summarize only verified paired H15a results."""
import argparse
import json
from pathlib import Path

from tools.h0.h15_residual import BASE, REG, TERMS, a, historical


def summarize(out):
    path = out/"rows.jsonl"
    checks = json.loads((out/"verified.json").read_bytes())
    for key, file in (("registration",REG),("amendment",REG.with_name("h15a_replay_1_5.txt")),
                      ("baseline",BASE),("rows",path)):
        if checks[key]!=a.screen.digest(file):
            raise ValueError(key)
    rows = [json.loads(line) for line in path.read_text().splitlines()]
    for row,line in zip(rows,BASE.read_text().splitlines(),strict=True):
        historical(row,json.loads(line))
    eligible = [r for r in rows if r["n"]>=50]
    report = {k:max(abs(r[k] or 0) for r in eligible)
              for k in ("pixel_max","pair_max","shipped_drift","hard_drift")}
    for look in a.LOOKS:
        group = [r for r in eligible if r["look"]==look]
        measured = [r for r in group if r["pairs"]>=1000]
        failures = [r["clip"] for r in measured if r["hard"]>r["shipped"]+.02]
        without = {k:[r["clip"] for r in measured
                      if r["terms"][k]["without"]>r["shipped"]+.02] for k in TERMS}
        report[look] = dict(eligible=len(group), measured=len(measured),
                            pairs=sum(r["pairs"] for r in measured),
                            incomplete=[r["clip"] for r in group if r["pairs"]<1000],
                            failures=failures, without=without)
    return report


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    print(json.dumps(summarize(parser.parse_args().out),indent=2))
