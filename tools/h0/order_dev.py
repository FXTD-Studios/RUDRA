"""H7 development-only neighbour-order constraint on frozen H6 gain tables."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np
from scipy.sparse import csr_matrix
from scipy.sparse.csgraph import dijkstra

from tools.h0.edge_audit import edges
from tools.h0.ictcp_dev import DEFAULT, ROOT, W, compare_output, decode, digest, dump, project_stops, results
from tools.h0.luma_dev import finish
from tools.h0.surface_dev import REG as H6, finalize_surface_checks, gain

REG = ROOT / "configs/experiments/h7_order_dev_1_5.json"
PARTIAL = ROOT / "configs/experiments/h7b_order_dev_1_5.json"


def neighbours(a):
    return ((a[:-1], a[1:]), (a[:, :-1], a[:, 1:]))


def envelope(y, request):
    """Every node bounds every other node by its own request plus the shortest path cost."""
    n = y.size
    ids = np.arange(n, dtype=np.int32).reshape(y.shape)
    left, right = (np.concatenate([v.ravel() for v in group]) for group in zip(*neighbours(ids)))
    log = np.log2(np.maximum(y.ravel(), 1e-9))
    cost = .5 * np.abs(log[left] - log[right])
    # Sparse storage must retain zero-weight arcs for ties and protected pixels.
    start = np.concatenate((left, right, np.full(n, n, dtype=np.int32)))
    end = np.concatenate((right, left, ids.ravel()))
    weight = np.concatenate((cost, cost, request.ravel()))
    graph = csr_matrix((weight, (start, end)), shape=(n+1, n+1))
    return dijkstra(graph, indices=n)[:n].reshape(y.shape)


def bounded_gain(p, c, grid):
    request = gain(p, c, grid)
    peak = p.max(-1)
    request[(peak <= 0) | (peak > 1000)] = 0.
    return envelope(p @ W, request)


def restore_order(p, q):
    """Every pass removes at least one adjustment. Restoring a pair's darker endpoint is safe
    because the other endpoint cannot fall below its baseline value."""
    y = p @ W
    z = q @ W
    result = q.copy()
    removed = z < y
    result[removed] = p[removed]
    z[removed] = y[removed]
    passes = 0
    while True:
        reset = np.zeros_like(removed)
        for (u, v), (a, b), (first, second) in zip(neighbours(y), neighbours(z), neighbours(reset)):
            split = (u == v) & (a != b)
            first |= split | ((u < v) & (a >= b))
            second |= split | ((v < u) & (b >= a))
        if not reset.any():
            return result, int(removed.sum()), passes
        if not np.any(reset & ~removed):
            raise RuntimeError("Order correction stalled")
        result[reset] = p[reset]
        z[reset] = y[reset]
        removed |= reset
        passes += 1


def partial_order(p, q, stops):
    """Retain the feasible part of a lift before falling back to full restoration."""
    y = p @ W
    out = q.copy()
    remaining = stops.copy()
    drift = 0.
    passes = 0
    for _ in range(32):
        z = out @ W
        limit = np.full_like(y, np.inf)
        for (u, v), (a, b), (first, second) in zip(neighbours(y), neighbours(z), neighbours(limit)):
            split = (u == v) & (a != b)
            np.minimum(first, b, out=first, where=(u < v) & (a >= b))
            np.minimum(second, a, out=second, where=(v < u) & (b >= a))
            first[split] = second[split] = 0.
        limit[z < y] = 0.
        bad = np.isfinite(limit)
        if not bad.any():
            break
        passes += 1
        hi, current = limit[bad], z[bad]
        active = hi > 0
        reduced = np.zeros_like(hi)
        reduced[active] = np.maximum(0., remaining[bad][active] -
                                     np.log2(current[active]/hi[active]) - .0005)
        original = p[bad]
        trial, err = project_stops(original, reduced, iterations=24)
        drift = max(drift, err)
        value = trial @ W
        fallback = (value < y[bad]) | (value >= current)
        trial[fallback] = original[fallback]
        reduced[fallback] = 0.
        out[bad] = trial
        remaining[bad] = reduced
    out, _, extra = restore_order(p, out)
    resets = np.any(q != p, axis=-1) & np.all(out == p, axis=-1)
    return out, int(resets.sum()), passes + extra, drift


def transform(p, c, grid, *, partial=False):
    stops = bounded_gain(p, c, grid)
    q, drift = project_stops(p, stops, iterations=24)
    if partial:
        out, resets, passes, err = partial_order(p, q, stops)
        drift = max(drift, err)
    else:
        out, resets, passes = restore_order(p, q)
    y, z = p @ W, out @ W
    stats = dict(resets=resets, passes=passes, pairs=0, reversed=0, flattened=0, split=0)
    for axis in (0, 1):
        a, b = np.sign(np.diff(y, axis=axis)), np.sign(np.diff(z, axis=axis))
        stats["pairs"] += a.size
        stats["reversed"] += int((a*b < 0).sum())
        stats["flattened"] += int(((a != 0) & (b == 0)).sum())
        stats["split"] += int(((a == 0) & (b != 0)).sum())
    return out, drift, stats


def inherited(p, t, c, q, limit):
    y = t @ W
    valid = (y >= 203) & (y <= 1000) & (c.max(-1) < 250)
    n = old = 0
    for axis, (first, second) in enumerate(neighbours(valid)):
        pair = first & second
        base, ref, final = (np.diff(np.log2(np.maximum(a @ W, 1e-6)), axis=axis)[pair]
                            for a in (p, t, q))
        flipped = (np.abs(final-ref) >= limit) & (final*ref < 0)
        n += int(flipped.sum())
        old += int((flipped & (base*ref < 0)).sum())
    return {"new": n-old, "inherited": old}


def run(root, surface, *, partial=False):
    registration = PARTIAL if partial else REG
    if digest(surface) != json.loads(registration.read_text())["surface_sha256"]:
        raise ValueError("Expected frozen H6 models")
    plan = json.loads(H6.read_text())
    for stem in ("inputs", "measurements"):
        if digest(root / (stem + ".json")) != plan[stem + "_sha256"]:
            raise ValueError("Unexpected H0 frames")
    titles = [x["asset"].split("_")[1] for x in json.loads((root / "inputs.json").read_text())["inputs"]]
    data = json.loads((root / "measurements.json").read_text())
    fits = json.loads(surface.read_text())["fits"]

    def one(k):
        title = titles[int(k[:2])]
        family = k.split("_", 1)[1]
        fit = fits[title + "/" + family]
        if any(titles[int(i[:2])] == title or i.split("_", 1)[1] != family for i in fit["train"]):
            raise ValueError("Training leakage")
        d = root / k
        movie = d / f"canonical_{DEFAULT}.mkv"
        rows = data[k]["results"]
        if digest(movie) != rows[DEFAULT]["output_sha256"] or digest(d / "canonical.mkv") != rows[DEFAULT]["source_sha256"]:
            raise ValueError(k)
        t, c = np.load(d / "truth.npy"), np.load(d / "canonical.npy")
        p = decode(movie, t.shape)
        q, drift, stats = transform(p, c, np.array(fit["grid"]), partial=partial)
        r = compare_output(k, p, t, c, rows, q, drift)
        r["order"] = stats
        if r["trim"] and r["eligible"]:
            edge = edges(p, t, c, {"candidate": q})["candidate"]
            attribution = inherited(p, t, c, q, edge["p95"])
            if sum(attribution.values()) != edge["counts"]["reversal"]:
                raise ValueError("Incomplete reversal accounting")
            r.update(edge=edge, attribution=attribution)
        return r

    with ThreadPoolExecutor(max_workers=3) as pool:
        rows = dict(zip(data, pool.map(one, data)))
    report = finish(results(rows))
    finalize_surface_checks(report)
    report["order"] = {k: sum(r["order"][k] for r in rows.values())
                       for k in ("pairs", "reversed", "flattened", "split", "resets")}
    report["max_passes"] = max(r["order"]["passes"] for r in rows.values())
    trims = [r for r in rows.values() if "edge" in r]
    report["attribution"] = {k: sum(r["attribution"][k] for r in trims) for k in ("new", "inherited")}
    report["checks"].update(order=len(rows) == 96 and all(report["order"][k] == 0 for k in
                            ("reversed", "flattened", "split")),
                            attribution=len(trims) == 17 and report["attribution"]["new"] == 0)
    if partial:
        report["checks"]["restorations"] = report["order"]["resets"] < 403160
    report["verdict"] = "PASS" if all(report["checks"].values()) else "FAIL"
    return dict(registration=digest(registration), **report)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for key in ("root", "surface", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--partial", action="store_true")
    args = parser.parse_args()
    dump(args.out, run(args.root, args.surface, partial=args.partial))
