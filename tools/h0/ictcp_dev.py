"""H3 known-family offline diagnostic. Keep PQ LMS differences through a shoulder adjustment."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0.dev_screen import DEFAULT, ROOT, decode, digest, dump
from tools.h0.family_dev import REG as H2, smooth
from tools.h0.highlight_only import evaluate, summary
from tools.h0.metrics import W, picture
from tools.b0.run import pq_to_nits
from tools.step14_highlight_colour import LMS, b9_pq, ictcp

REG = ROOT / "configs/experiments/h3_ictcp_dev_1_5.json"
INV = np.linalg.inv(LMS).T
MAX_CODE = int(np.floor(65535 * b9_pq(1000.)))


def move(rgb, stops, *, iterations=12):
    """Shift intensity only. Shorten steps crossing the RGB cube instead of clipping channels."""
    linear = rgb @ LMS.T
    pq = b9_pq(linear)
    delta = (b9_pq(linear * np.exp2(stops[:, None])) - pq)[:, :2].mean(axis=1)

    def project(code):
        out = pq_to_nits(code) @ INV
        valid = ((code >= 0) & (code <= 1) & (out >= 0) & (out <= 1000)).all(axis=1)
        return out, valid

    out, ok = project(pq + delta[:, None])
    bad = ~ok
    if bad.any():
        base = pq[bad]
        shift = delta[bad]
        best = rgb[bad].copy()
        lo, hi = np.zeros_like(shift), np.ones_like(shift)
        for _ in range(iterations):
            mid = (lo + hi) / 2
            trial, valid = project(base + (mid * shift)[:, None])
            best[valid] = trial[valid]
            lo = np.where(valid, mid, lo)
            hi = np.where(valid, hi, mid)
        out[bad] = best
    out[delta == 0] = rgb[delta == 0]
    return out


def correct(p, c, knots, *, filter_stops=None, gain_model=None, iterations=12):
    if len(knots) < 2:
        return p, 0.
    if gain_model is None:
        code = c.max(-1).astype(float)
        gain = np.interp(code, sorted(knots), [knots[k] for k in sorted(knots)])
        stops = np.clip(gain, -2., 2.) * smooth((code - 165)/40)
    else:
        stops = gain_model(p, c, knots)
    if filter_stops is not None:
        stops = filter_stops(stops)
    return project_stops(p, stops, iterations=iterations)


def project_stops(p, stops, *, iterations):
    use = (stops != 0) & (p.max(-1) <= 1000) & (p.max(-1) > 0)
    if not use.any():
        return p, 0.
    before = p[use]
    after = move(before, stops[use], iterations=iterations)
    drift = float(np.abs(ictcp(after)[:, 1:] - ictcp(before)[:, 1:]).max())
    encoded = np.minimum(MAX_CODE, np.rint(65535 * b9_pq(after)))
    original = np.rint(65535 * b9_pq(before))
    changed = np.any(encoded != original, axis=1)
    result = before.copy()
    result[changed] = pq_to_nits(encoded[changed] / 65535)
    q = p.copy()
    q[use] = result
    return q, drift


def compare(name, p, t, c, rows, knots, *, filter_stops=None, gain_model=None, iterations=12):
    q, drift = correct(p, c, knots, filter_stops=filter_stops, gain_model=gain_model, iterations=iterations)
    return compare_output(name, p, t, c, rows, q, drift)


def compare_output(name, p, t, c, rows, q, drift):
    a = rows[DEFAULT]
    b = picture(q[None], t[None], c[None])
    choice = DEFAULT if np.array_equal(p, q) else "ictcp"
    row = evaluate(name, choice, rows, p, q, t, c, measured=b)
    for key, field in (("hue", "median_itp_hue_degrees"), ("contrast", "contrast_error_p95_stops")):
        if a[field] is not None and b[field] is None:
            raise ValueError("Lost measurement in " + name)
        row[key] = None if a[field] is None else b[field] - a[field]
    y = t @ W
    code = c.max(-1)
    mask = ((y >= 203) & (y <= 1000) & (code > 165) & (code < 250) &
            (np.ptp(p, axis=-1) / np.maximum(p.max(-1), 1e-9) >= .45))
    row.update(drift=drift, spread=int(mask.sum()), spread_changed=int((mask & np.any(q != p, axis=-1)).sum()))
    return row


def results(rows):
    records = list(rows.values())
    report = summary(records)
    real = [r for r in records if r["trim"]]
    switched = [k for k, r in rows.items() if r["choice"] != DEFAULT]
    losses = [k for k in switched if rows[k]["pu"][1] < -1]
    eligible = [r for r in records if r["eligible"]]
    trims = [r for r in eligible if r["trim"]]
    hue = [r["hue"] for r in real if r["hue"] is not None]
    drift = max(r["drift"] for r in records)
    report.update(all_switched=len(switched), losses=losses, max_drift=drift, paired_hue=len(hue),
                  hue_change=float(np.mean(hue)) if hue else None,
                  spread=sum(r["spread"] for r in trims), spread_changed=sum(r["spread_changed"] for r in trims))
    checks = report["checks"]
    checks.update(all_loss=len(losses) < .02 * len(switched), paired_colour=report["paired_real_colour"] == 22,
                  population=len(eligible) == 85 and len(trims) == 17, fixed_chroma=drift <= 1e-9,
                  hue=len(hue) >= 22 and report["hue_change"] <= 0)
    for label, group in (("contrast", eligible), ("real_contrast", trims)):
        values = [r["contrast"] for r in group if r["contrast"] is not None]
        report[label] = float(np.mean(values)) if values else None
        checks[label] = bool(values) and len(values) == len(group) and report[label] <= 0
    report["families"] = {}
    for family in ("aces1", "agx", "camera_log", "real_trim"):
        group = [r for k, r in rows.items() if k.endswith("_" + family) and r["eligible"]]
        report["families"][family] = dict(n=len(group), stops=float(np.mean([r["improvement"] for r in group])),
                                         worse=sum(r["improvement"] < 0 for r in group))
    return dict(report, verdict="PASS" if all(checks.values()) else "FAIL", rows=rows)


def run(root, path, *, registration=REG, filter_stops=None, gain_model=None, measure=compare):
    if digest(path) != json.loads(registration.read_text())["family_sha256"]:
        raise ValueError("Unexpected fitted knots")
    if digest(root / "measurements.json") != json.loads(H2.read_text())["measurements_sha256"]:
        raise ValueError("Unregistered development inputs")
    models = json.loads(path.read_text())["knots"]
    records = json.loads((root / "measurements.json").read_text())
    if models.keys() != records.keys() or len(records) != 96:
        raise ValueError("Incomplete folds")

    def one(name):
        d = root / name
        movie = d / f"canonical_{DEFAULT}.mkv"
        rows = records[name]["results"]
        a = rows[DEFAULT]
        if digest(movie) != a["output_sha256"] or digest(d / "canonical.mkv") != a["source_sha256"]:
            raise ValueError(name)
        t, c = np.load(d / "truth.npy"), np.load(d / "canonical.npy")
        knots = {int(k): v for k, v in models[name].items()}
        return measure(name, decode(movie, t.shape), t, c, rows, knots,
                       filter_stops=filter_stops, gain_model=gain_model)

    with ThreadPoolExecutor(max_workers=3) as pool:
        rows = dict(zip(records, pool.map(one, records)))
    return dict(registration=digest(registration), **results(rows))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for key in ("root", "family", "out"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    dump(args.out, run(args.root, args.family))
