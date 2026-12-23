"""Read existing scores only. Never read pixels or alter the B0 registration or verdicts."""
import argparse
import json
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BANDS = ("shadows", "midtones", "highlights", "clipped")
SHA = "9208946e6923f5115f1c374040c9ed9e4651fd4c08b45c8b06fbf80e08843261"
PREFIX = "temporal.still_p95."


def index(records, expected):
    result = {}
    for r in records:
        key = r["clip"]
        if key in result or "error" in r:
            raise ValueError(f"Duplicate or errored clip {key}")
        result[key] = r
    if result.keys() != set(expected):
        raise ValueError(f"Clip ID mismatch: {set(expected) ^ result.keys()}")
    return result


def inspect_row(r):
    q = r["qa"]
    if q["tool"]["config_sha256"] != SHA:
        raise ValueError("Wrong QA configuration")
    if [(f["index"], f["frame_number"]) for f in q["frames"]] != [(i, i) for i in range(48)]:
        raise ValueError("Missing, duplicated or unordered QA frames")
    checks = [c for c in q["checks"] if c["id"].startswith(PREFIX)]
    if len(checks) != 4 or {c["id"] for c in checks} != {PREFIX + b for b in BANDS}:
        raise ValueError("Incomplete or duplicate bands")
    for c in checks:
        if c["limit"] != .10 or c["verdict"] not in {"PASS", "FAIL", "REVIEW", "NOT_MEASURED"}:
            raise ValueError("Incorrect limit or unknown verdict")
        if c["verdict"] in {"PASS", "FAIL"} and (
                c["value"] is None or (c["value"] > .10) != (c["verdict"] == "FAIL")):
            raise ValueError("Verdict inconsistent with the registered limit")
    if not 0 <= r["frames"] <= 48:
        raise ValueError("Invalid picture coverage")
    return {c["id"][len(PREFIX):]: c for c in checks}


def read(path):
    return [json.loads(s) for s in path.read_text(encoding="utf8").splitlines() if s.strip()]


def audit(master, delivery):
    scenes = json.loads((ROOT / "configs/benchmark_hdr_v1/fresh_split.json").read_text())["test"]
    expected = {f"tif_{s}_{frames}_1" for s in scenes for frames in ("0-47", "1000-1047")}
    if len(expected) != 192:
        raise ValueError("Unexpected baseline split")
    metadata = index(read(ROOT / "reports/h1a/h1a_rows.jsonl"), expected)
    m, d = index(read(master), expected), index(read(delivery), expected)
    stats = {b: Counter() for b in BANDS}
    coverage, qa, transitions = Counter(), Counter(), Counter()
    shadows, missing = [], {}
    for key in sorted(expected):
        mc, dc = inspect_row(m[key]), inspect_row(d[key])
        if metadata[key]["scene"] != m[key]["scene"] or d[key]["scene"] != m[key]["scene"]:
            raise ValueError("Scene mismatch for " + key)
        if m[key]["frames"] != 48:
            missing[key] = 48 - m[key]["frames"]
        qa[m[key]["qa"]["verdict"]] += 1
        coverage[sum(c["verdict"] != "NOT_MEASURED" for c in mc.values())] += 1
        for band, check in mc.items():
            stats[band][check["verdict"]] += 1
        def verdict(checks):
            vals = {c["verdict"] for c in checks.values()}
            return next(k for k in ("FAIL", "REVIEW", "PASS", "NOT_MEASURED") if k in vals)
        transitions[verdict(mc) + " to " + verdict(dc)] += 1
        if mc["shadows"]["verdict"] == "FAIL":
            tag = metadata[key]
            shadows.append({"clip": key, "master": mc["shadows"]["value"], "hdr10": dc["shadows"]["value"],
                            "look": tag["path"], "transfer": tag["oetf"], "codec": tag["codec"],
                            "graded": bool(tag["grade"]), "bpp": tag["bpp"]})
    return {"bands": stats, "measured_bands_per_clip": coverage, "master_to_delivery": transitions,
            "overall_qa": qa, "missing_picture_frames": missing, "shadow_failures": shadows,
            "transfers": Counter(r["oetf"] for r in metadata.values())}


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("master", type=Path)
    p.add_argument("delivery", type=Path)
    p.add_argument("out", type=Path)
    args = p.parse_args()
    result = audit(args.master, args.delivery)
    with args.out.open("x", encoding="utf8") as f:
        json.dump(result, f, indent=2, allow_nan=False)
