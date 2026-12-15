"""Bound the selector's effect to bright pixels. Offline development experiment only."""
import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

from tools.h0.compare import interval
from tools.h0.dev_screen import DEFAULT, ROOT, decode, digest, dump
from tools.h0.metrics import W, picture

REG = ROOT / "configs/experiments/h1_highlight_only_dev_1_5.json"


def blend(base, other, codes):
    y = base @ W
    ramp = np.clip((codes.max(-1).astype(float) - 165) / 65, 0., 1.)
    strength = ramp**2 * (3 - 2*ramp)
    ratio = np.divide(other @ W, y, out=np.ones_like(y), where=y > 0)
    stops = np.log2(np.clip(ratio, 2.**-1.5, 2.**1.5)) * strength
    ceiling = np.maximum(1., 1000. / np.maximum(base.max(-1), 1e-9))
    return base * np.minimum(2.**stops, ceiling)[..., None]


def one(root, name, chosen, rows):
    d = root / name
    t, c = np.load(d / "truth.npy"), np.load(d / "canonical.npy")
    def load(curve):
        path = d / f"canonical_{curve}.mkv"
        if digest(path) != rows[curve]["output_sha256"]:
            raise ValueError("Native render differs from prior screen")
        return decode(path, t.shape)
    p = load(DEFAULT)
    q = p if chosen == DEFAULT else blend(p, load(chosen), c)
    return evaluate(name, chosen, rows, p, q, t, c)


def evaluate(name, chosen, rows, p, q, t, c, *, measured=None):
    mask = c.max(-1) <= 165
    bright = (c.max(-1) < 250) & (t @ W >= 203) & (t @ W <= 1000)
    valid = int(bright.sum()) >= 50
    a = rows[DEFAULT]
    b = picture(q[None], t[None], c[None]) if measured is None else measured
    if a["primary"]["pixels"] != b["primary"]["pixels"]:
        raise ValueError("Unpaired primary masks")
    pu = [b["raw_pu"][ev]["db"] - a["raw_pu"][ev]["db"] for ev in ("-3", "0", "3")]
    ac, bc = a["median_colour_only_de_itp"], b["median_colour_only_de_itp"]
    return {"shot": name[:2], "trim": name.endswith("_real_trim"), "choice": chosen, "eligible": valid,
            "support": int(bright.sum()), "active": int(np.sum(bright & np.any(q != p, axis=-1))),
            "identity": bool(np.array_equal(p[mask], q[mask]) and (chosen != DEFAULT or np.array_equal(p, q))),
            "peak": bool((q.max(-1) <= np.maximum(p.max(-1), 1000.) + 1e-9).all()),
            "pu": pu, "colour": bc - ac if ac is not None and bc is not None else None,
            "improvement": a["primary"]["mae_median"] - b["primary"]["mae_median"] if valid else None,
            "room": a["primary"]["mae_median"] - min(rows[k]["primary"]["mae_median"] for k in
                      (DEFAULT, "agx", "hable", "camera_log", "reinhard")) if valid else None}


def summary(records):
    eligible = [r for r in records if r["eligible"]]
    switched = [r for r in eligible if r["choice"] != DEFAULT]
    real = [r for r in records if r["trim"]]
    colour = [r["colour"] for r in real if r["colour"] is not None]
    pu = np.mean([r["pu"] for r in real], axis=0)
    room = sum(r["room"] for r in eligible)
    coverage = len(switched) / max(1, len(eligible))
    active = sum(r["active"] for r in eligible) / max(1, sum(r["support"] for r in eligible))
    loss = sum(r["pu"][1] < -1 for r in switched) / max(1, len(switched))
    gain = sum(r["improvement"] for r in eligible)/room if room else 0.
    groups = sorted({r["shot"] for r in eligible})
    ci = interval(np.array([np.mean([r["improvement"] for r in eligible if r["shot"] == g]) for g in groups]))
    checks = {"capture": gain >= .60, "coverage": coverage >= .50, "active": active >= .50,
              "loss": loss < .02, "real_pu": len(real) == 24 and bool((pu >= 0).all()),
              "colour": bool(colour) and float(np.mean(colour)) <= 0,
              "identity": all(r["identity"] for r in records), "peak": all(r["peak"] for r in records),
              "improvement": ci[0] > 0}
    return {"checks": checks, "verdict": "PASS" if all(checks.values()) else "FAIL",
            "capture": gain, "active": active, "coverage": coverage, "loss": loss, "eligible": len(eligible),
            "switched": len(switched), "real_pu_change": pu.tolist(), "ci_stops": ci,
            "colour_change": float(np.mean(colour)) if colour else None, "paired_real_colour": len(colour)}


def run(root, picker):
    reg = json.loads(REG.read_text())
    path = root / "measurements.json"
    if digest(path) != reg["measurements_sha256"] or digest(picker) != reg["picker_sha256"]:
        raise ValueError("Unexpected development inputs")
    data, choices = json.loads(path.read_text()), json.loads(picker.read_text())["decisions"]
    if data.keys() != choices.keys() or len(data) != 96:
        raise ValueError("Incomplete input")
    with ThreadPoolExecutor(max_workers=3) as pool:
        rows = list(pool.map(lambda k: one(root, k, choices[k], data[k]["results"]), data))
    return {"registration": digest(REG), **summary(rows), "rows": dict(zip(data, rows))}


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("root", type=Path)
    p.add_argument("picker", type=Path)
    p.add_argument("out", type=Path)
    a = p.parse_args()
    dump(a.out, run(a.root, a.picker))
