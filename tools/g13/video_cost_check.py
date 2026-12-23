"""Single-candidate check on additional G03 development scenes."""
import argparse
import json
from pathlib import Path

from tools.g13 import video_capture, video_isolate
from tools.g13.video_cost import ROOT, TRANSFERS, index, options, select

CHECK = ROOT/"configs/experiments/g03_video_cost_check_1_5.json"


def assess(rows, candidate):
    scenes = json.loads(CHECK.read_bytes())["data"]
    keys = [name+"_"+t for name in scenes for t in TRANSFERS]
    if set(rows) != {(k, a) for k in keys for a in ("shipped", "lossless", "qp1", candidate)}:
        raise ValueError("Missing arm")
    support = {t: 0 for t in TRANSFERS}
    failures = []
    size, reference = 0, 0
    for key in keys:
        row = rows[key, candidate]
        qp1 = rows[key, "qp1"]
        if row["result"] != "NOT_MEASURED":
            support[key.rsplit("_", 1)[1]] += 1
            if not row["qualifies"]:
                failures.append(key)
        if row["bytes"] > qp1["bytes"]:
            failures.append(key+" size")
        size += row["bytes"]
        reference += qp1["bytes"]
    return dict(candidate=candidate, support=support, failures=failures, bytes=size, qp1_bytes=reference,
                passed=not failures and min(support.values()) >= 2 and 10*size <= 9*reference)


def run(cli, source, study, out):
    decision = json.loads((study/"decision.json").read_bytes())
    winner = select(index(study/"scores.jsonl"))
    if not winner or not decision["passed"] or decision["candidate"] != winner:
        raise ValueError("No passing cost selection")
    out.mkdir()
    cap, replay = out/"capture", out/"replay"
    video_capture.run(cli, source, cap, CHECK)
    for name in json.loads(CHECK.read_bytes())["data"]:
        current = video_capture.probe(cap/f"{name}_ffv1rgb16.mkv", "gbrp16le", "pc")
        historical = video_capture.probe(source/f"tif_{name}_4k_0-8_1.shipped.mkv", "gbrp16le", "pc")
        if current != historical:
            raise ValueError("Changed master "+name)
    video_isolate.run(cap, replay, registration=CHECK, arms=("shipped", "lossless", "qp1", winner),
                      options=options)
    result = assess(index(replay/"scores.jsonl"), winner)
    (out/"decision.json").write_text(json.dumps(result, indent=2)+"\n")
    print(result)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for arg in ("cli", "source", "study", "out"):
        parser.add_argument(arg, type=Path)
    run(**vars(parser.parse_args()))
