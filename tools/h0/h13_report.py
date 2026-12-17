"""H13 checks including all previous gates and matched observations."""
import argparse
import json
from pathlib import Path

from tools.h0.h9_report import check
from tools.h0.h11_report import motion_failures,matched_motion,prior
from tools.h0.h12_motion import history


def group(rows):
    scores = check(rows,"bounded")
    ref = check(rows,"continuous")
    scores["fallback"] = [r["clip"] for r in rows if r["gain"] is None]
    if scores["fallback"]:
        scores["missing"].append("shot support")
    scores["matched_motion"] = matched_motion(ref,scores)
    if motion_failures(scores)>motion_failures(ref):
        scores["failed"].append("more motion failures vs H10")
    if scores["candidate"]["contrast"]>ref["candidate"]["contrast"]:
        scores["failed"].append("contrast vs H10")
    scores["passed"] = not (scores["failed"] or scores["missing"])
    return scores


def summarize(rows,ramp):
    old,prev = history(),prior()
    if len(rows)!=20 or {r["clip"] for r in rows}!=set(old):
        raise ValueError("Incomplete panel")
    merged = []
    matched = {}
    for row in rows:
        name = row["clip"]
        if (row["gain"]!=old[name]["gains"]["known"]["gain"] or row["shipped"]!=old[name]["shipped"]
                or row["parts"]["known"]!=old[name]["parts"]["known"]
                or row["parts"]["shipped"]!=old[name]["parts"]["shipped"]):
            raise ValueError("Changed history")
        merged.append(dict(row,continuous=prev[name]["continuous"]))
        if row["gain"] is not None and row["shipped"]["motion_pairs"]>=1000:
            matched[name] = row["gain"]
    if len(matched)!=14 or {r["clip"]:r["gain"] for r in ramp["rows"]}!=matched:
        raise ValueError("Unexpected gain panel")
    scores = {k:group([r for r in merged if k=="pooled" or r["look"]==k])
              for k in ("pooled","aces1","aces2")}
    tails = {k:sum(r["parts"][k]["away"]["tail"] for r in rows if r["clip"] in matched)
             for k in ("shipped","known","bounded")}
    # The original numeric limit used all 20 clips. Preserve it alongside
    # the stricter 14-clip reference, verified against the pinned H11 records.
    all_known = sum(r["parts"]["known"]["away"]["tail"] for r in old.values())
    matched_known = sum(old[n]["parts"]["known"]["away"]["tail"] for n in matched)
    if (all_known!=2060560 or tails["known"]!=matched_known or matched_known!=2043120
            or scores["pooled"]["matched_motion"]["h10"]!=7):
        raise ValueError("Changed reference")
    motion = scores["pooled"]["matched_motion"]
    checks = dict(ramp=ramp["passed"] and all(r["eligible"]==77 and r["passed"] for r in ramp["rows"]),
                  registered_number=tails["bounded"]<all_known,
                  matched_noncrossing=tails["bounded"]<matched_known,matched_motion=motion["h11"]<=7,
                  all_groups=all(v["passed"] for v in scores.values()))
    for s in scores.values():
        m = s["matched_motion"]
        m["h13"] = m.pop("h11")
    return dict(scores=scores,noncrossing=tails,checks=checks,passed=all(checks.values()))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("data",type=Path)
    parser.add_argument("ramp",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    report = summarize(list(map(json.loads,args.data.read_bytes().splitlines())),json.loads(args.ramp.read_bytes()))
    with args.out.open("x") as f:
        json.dump(report,f,allow_nan=False,indent=2)
