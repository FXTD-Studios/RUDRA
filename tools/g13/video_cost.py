"""G03 short video replay comparison. See g03_video_cost_1_5.json."""
import argparse
import hashlib
import json
from pathlib import Path
from statistics import median
import time

from tools.g13.isolate import raw
from tools.g13.video_isolate import REG, TRANSFERS, d, run, video_options, video_parts

ROOT = d.ROOT
ARMS = tuple(json.loads((ROOT/"configs/experiments/g03_video_cost_1_5.json").read_bytes())["arms"])
KEYS = [name+"_"+target for name in json.loads(REG.read_bytes())["data"] for target in TRANSFERS]


def options(arm, params):
    if arm not in ARMS:
        return video_options(arm, params)
    return ["-preset", arm[:-1], "-x265-params", params+f":qp={arm[-1]}:psy-rd=0:psy-rdoq=0"]


def index(path):
    rows = [json.loads(line) for line in path.read_bytes().splitlines()]
    result = {(r["key"], r["arm"]): r for r in rows}
    if len(result) != len(rows):
        raise ValueError("Duplicate result")
    return result


def select(rows):
    reference = sum(rows[k, "qp1"]["bytes"] for k in KEYS)
    candidates = {}
    for arm in ARMS:
        size = sum(rows[k, arm]["bytes"] for k in KEYS)
        if size*10 <= reference*9 and all(rows[k, arm]["qualifies"] and
                rows[k, arm]["bytes"] <= rows[k, "qp1"]["bytes"] for k in KEYS):
            candidates[arm] = size
    return min(candidates, key=candidates.get) if candidates else None


def confirm(capture, out, rows, winner):
    totals = {t: {"qp1": 0., winner: 0.} for t in TRANSFERS}
    with (out/"times.jsonl").open("x") as log:
        for i, key in enumerate(KEYS):
            target = key.rsplit("_", 1)[1]
            src, params, tail = video_parts(capture/key, target)
            times = {"qp1": [], winner: []}
            for rep in range(3):
                order = ("qp1", winner) if (i+rep)%2 == 0 else (winner, "qp1")
                for arm in order:
                    dst = out/f"{key}_{arm}_{rep}.mp4"
                    cmd = src+["-c:v", "libx265"]+options(arm, params)+tail+[str(dst)]
                    start = time.perf_counter()
                    d.ff(cmd, b"")
                    elapsed = time.perf_counter()-start
                    sig = hashlib.sha256(raw(dst)).hexdigest()
                    if sig != rows[key, arm]["decoded"] or dst.stat().st_size != rows[key, arm]["bytes"]:
                        raise ValueError("Replay mismatch "+key+" "+arm)
                    times[arm].append(elapsed)
                    log.write(json.dumps(dict(key=key, arm=arm, rep=rep, seconds=elapsed, decoded=sig,
                                              bytes=dst.stat().st_size))+"\n")
                    log.flush()
            for arm in times:
                totals[target][arm] += median(times[arm])
    ratio = sum(v[winner] for v in totals.values())/sum(v["qp1"] for v in totals.values())
    return dict(candidate=winner, totals=totals, ratio=ratio,
                passed=ratio <= .9 and all(v[winner] <= v["qp1"] for v in totals.values()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("capture", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    prior = index(ROOT/"reports/h0/g03_video_isolation.jsonl")
    run(args.capture, args.out, arms=("shipped", "qp1", *ARMS), options=options, prior=prior)
    results = index(args.out/"scores.jsonl")
    chosen = select(results)
    print("Selection", chosen, flush=True)
    result = confirm(args.capture, args.out, results, chosen) if chosen else dict(candidate=None, passed=False)
    (args.out/"decision.json").write_text(json.dumps(result, indent=2)+"\n")
    print(result)
