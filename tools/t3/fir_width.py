"""Run the registered G02 dev stress screen without the pilot."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

from tools.t3.shadow_fir import CLIP, run, sc


def decision(row):
    a, b = row["shipped"], row["candidate"]
    local = row["local"]
    failures = []
    for k, x in a["bands"].items():
        y = b["bands"][k]
        if y["pairs"] != x["pairs"]:
            failures.append(k+" support")
        if y["result"] == "FAIL" and (k == "shadows" or x["result"] != "FAIL"):
            failures.append(k)
    if a["cuts"] != b["cuts"]:
        failures.append("cuts")
    for endpoint, count in (("level", "level_samples"), ("motion", "motion_pairs")):
        if local[count] >= 1000 and endpoint in local["failures"]:
            failures.append(endpoint)
    if local["delayed"]:
        failures.append("release")
    complete = local["complete"] and b["bands"]["shadows"]["result"] != "NOT_MEASURED"
    return dict(failures=failures, complete=complete,
                verdict="FAIL" if failures else ("PASS" if complete else "INCOMPLETE"))


def measure(name):
    row = run(None, True, name)
    row.update(decision(row))
    print(name, row["verdict"], row["failures"], flush=True)
    return row


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    entries = (sc.REPO/"reports/h0/g02_shadow_input.jsonl").read_text().splitlines()
    names = [json.loads(x)["clip"] for x in entries]
    names.remove(CLIP)
    if len(set(names)) != 17 or len(names) != 17:
        raise ValueError("Unexpected sample")
    with args.output.open("x") as out, ThreadPoolExecutor(max_workers=4) as pool:
        for result in pool.map(measure, names):
            print(json.dumps(result, allow_nan=False), file=out, flush=True)
