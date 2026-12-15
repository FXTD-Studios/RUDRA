"""Shot-level analysis for the registered H0/H1b development screen."""
import json
from collections import Counter
from concurrent.futures import ThreadPoolExecutor

import numpy as np

from tools.h0.dev_screen import DEFAULT, REG, decode, digest, dump
from tools.h0.metrics import picture
from row72_auto_source import decide
from step16_source_curve import frame_features


def interval(diff):
    gen = np.random.default_rng(20261215)
    draws = gen.choice(diff, size=(20000, len(diff))).mean(axis=1)
    return [float(x) for x in np.quantile(draws, [.025, .975])]


def compare(errors, curves, auto, real=False):
    """Leave each shot out of its own family choice. The oracle uses the target."""
    n = len(errors)
    if n < 8:
        return {"eligible": n, "decision": "INSUFFICIENT_COVERAGE"}
    x = np.asarray(errors)
    chosen = np.argmin(x.sum(axis=0) - x, axis=1)
    base = x[:, curves.index(DEFAULT)]
    selected = x[np.arange(n), chosen]
    d = base - selected
    ci = interval(d)
    gain = float(d.mean() / base.mean()) if base.mean() else 0.
    passed = gain >= .20 and ci[0] > 0
    return {
        "eligible": n, "default": float(base.mean()),
        "auto_proxy": float(x[np.arange(n), [curves.index(c) for c in auto]].mean()),
        "held_out_choice": float(selected.mean()), "oracle": float(x.min(axis=1).mean()),
        "choices": dict(Counter(curves[i] for i in chosen)), "gain_fraction": gain,
        "paired_improvement_stops_ci95": ci,
        "decision": "DIAGNOSTIC" if real else ("CONTINUE_RESEARCH" if passed else "FAIL")}


def summarize(records, reg):
    result = {}
    curves = [c for c in reg["curves"] if c not in reg["oracle_exclude"]]
    for look in reg["looks"]:
        data, auto, transfer = [], [], []
        for i in range(24):
            shot = records[f"{i:02d}_{look}"]
            rows = shot["results"]
            if rows[DEFAULT]["primary"]["pixels"] < 50:
                continue
            data.append([rows[c]["primary"]["mae_median"] for c in curves])
            auto.append(shot["auto_proxy"])
            if look != "real_trim":
                transfer.append([rows[c]["primary"]["mae_median"] for c in
                                 (DEFAULT, "srgb_raw", "srgb_normalized")])
        r = compare(data, curves, auto, real=look == "real_trim")
        if transfer:
            base, raw, norm = np.array(transfer).T
            r["transfer"] = {"canonical": float(base.mean()), "raw": float(raw.mean()),
                             "normalized": float(norm.mean()), "raw_minus_normalized_ci95": interval(raw - norm)}
        result[look] = r
    return result


def read_one(out, task):
    name, arm, curve = task
    d = out / name
    report = json.loads((d / f"{arm}_{curve}.part.mkv.json").read_text(encoding="utf8"))
    if (report["source_curve"] != curve or report["delivery_format"] != "ffv1rgb16"
            or report["timing"]["frames"] != 1 or report["input_contract"]["transfer"] != "rec709"):
        raise ValueError(f"Unexpected render provenance in {task}")
    t = np.load(d / "truth.npy")
    codes = np.load(d / f"{arm}.npy")
    canonical = np.load(d / "canonical.npy")
    movie = d / f"{arm}_{curve}.mkv"
    output = decode(movie, t.shape)
    row = picture(output[None], t[None], codes[None], canonical=canonical[None])
    row.update(output_sha256=digest(movie), source_sha256=digest(d / (arm + ".mkv")))
    return name, curve if arm == "canonical" else arm, row


def measure(out, reg, tasks):
    if (out / "summary.json").exists():
        raise FileExistsError("Use the stored development report")
    records = {}
    for name in sorted({t[0] for t in tasks}):
        c = np.load(out / name / "canonical.npy").astype(np.float32) / 255
        records[name] = {"auto_proxy": decide(frame_features(c))["source"], "results": {}}
    with ThreadPoolExecutor(max_workers=3) as pool:
        for name, key, row in pool.map(lambda task: read_one(out, task), tasks):
            records[name]["results"][key] = row
    result = {"scope": "24 dev shots, one frame each, no validation or release claim",
              "registration_sha256": digest(REG), "cli_sha256": reg["cli_sha256"], "renders": len(tasks),
              "looks": summarize(records, reg)}
    dump(out / "measurements.json", records)
    dump(out / "summary.json", result)
    print(json.dumps(result, indent=2))
