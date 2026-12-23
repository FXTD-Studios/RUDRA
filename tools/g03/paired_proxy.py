"""Common input and paired rejection checks for G03 HD proxy trials."""
import json
from pathlib import Path

import dither_trial as trial
from delivery_bands import measure
from lossless_check import digest
from preencode import g

KEY = "m480_hd"


def prepare(root, fmt, label):
    key = KEY
    master = root/f"{key}.master.mkv"
    g.validate_native(master, key, "master")
    meta = json.loads(Path(str(master)+".json").read_text())
    feed = root/"proxy"/f"{key}.{fmt}_exact.mp4"
    g.validate_delivery(g.probe(feed), key, fmt)
    if digest(feed) != json.loads(feed.with_suffix(".json").read_text())["digest"]:
        raise ValueError("Reference bytes changed")
    controls = [json.loads((root/f"{key}.{fmt}_{label}.bands.json").read_text())
                for label in ("native", "plain_tagged")]
    path = root/"proxy"/f"{key}.{fmt}_{label}.mp4"
    args = trial.arguments(fmt, "fixed", path, g.probe(master)["rate"], meta["max_cll"], meta["max_fall"])
    return master, feed, path, args, controls


def failures(result, controls, *, uhd=False):
    stats = result
    if len(controls) != 2 or any(stats["totals"][::2] != c["totals"][::2] for c in controls):
        raise ValueError("Support changed or missing control")
    if stats["motion_error_p95"] is None or stats["totals"][2] < g.SUPPORT:
        raise ValueError("Insufficient motion samples")
    return [name for name, fail in (
        ("flicker", stats["p95"] is None or stats["p95"] > .10),
        ("rate", result["peak_1s_mbps"] > (160 if uhd else 50)),
        ("level", result["level"] > (5.1 if uhd else 4.1)),
        ("motion_error", any(stats["motion_error_p95"] > c["motion_error_p95"] for c in controls)),
        ("suppression", any(stats["totals"][3] > c["totals"][3] for c in controls))) if fail]


def finish(master, path, fmt, controls, **extra):
    info = g.probe(path)
    g.validate_delivery(info, KEY, fmt)
    result = dict(proxy=True, format=fmt, tier=info["tier"], level=info["level"]/30,
                  **g.bitrate(info["packets"]), **measure(master, path, fmt), **extra)
    result["failures"] = failures(result, controls)
    path.with_suffix(".json").write_text(json.dumps(result, indent=2))
    print({k:v for k,v in result.items() if k not in ("frames","bins")}, flush=True)
