"""H15 signed motion error attribution, development data only."""
import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

from tools.h0 import h14_feasibility as a

REG = a.REG.with_name("h15_residual_1_5.json")
BASE = a.prev.ROOT / "reports/h0/h14_feasibility.jsonl"
TERMS = ("original_low", "decoded_low", "decoded_high", "invalid", "gain", "cap", "rounding")


def split(p, c, src, ref, direct=None):
    """Inputs are primary pixels only. Last columns are shipped and direct errors."""
    y, target = p @ a.h.W, ref @ a.h.W
    peak, mx = c.max(-1)/257., p.max(-1)
    if direct is None:
        direct = a.oracle(p, ref, src, c, False)
    log = np.log2(target)
    data = np.zeros((len(p), len(TERMS)+2))
    data[:, -2] = np.log2(np.maximum(y, .005))-log
    data[:, -1] = np.log2(np.maximum(direct @ a.h.W, .005))-log
    allowed = np.ones(len(p), bool)
    for j, blocked in enumerate((src.max(-1)<=165, peak<=165, peak>=250, (y<=0)|(mx>1000))):
        use = allowed & blocked
        data[use, j] = data[use, -2]
        allowed &= ~blocked
    u = allowed
    gain = np.exp2(np.log2(np.clip(target[u]/y[u], .25, 4.)))
    limited = np.minimum(gain, 1000/mx[u])
    before = np.log2(np.maximum(y[u]*gain, .005))
    after = np.log2(np.maximum(y[u]*limited, .005))
    data[u, 4] = before-log[u]
    data[u, 5] = after-before
    data[u, 6] = np.log2(np.maximum(direct[u] @ a.h.W, .005))-after
    return data


def check(x):
    delta = float(np.max(abs(x[:, :-2].sum(1)-x[:, -1]), initial=0))
    if not np.isfinite(x).all() or delta > 1e-9:
        raise ValueError("Reconstruction failed")
    return delta


def measure(light, codes, frames, truth):
    parts = []
    worst = 0.
    for i, (p,c,src,ref) in enumerate(zip(light,codes,frames,truth,strict=True)):
        use = a.primary(src,ref)
        log = np.log2(np.maximum(ref @ a.h.W,.005))
        data = np.zeros((*use.shape,len(TERMS)+2))
        direct = a.oracle(p,ref,src,c,False)
        values = split(p[use],c[use],src[use],ref[use],direct[use])
        worst = max(worst,check(values))
        data[use] = values
        if i:
            motion = use & last_use & (abs(log-last_log)>.10)
            parts.append(data[motion]-last[motion])
        last, last_use, last_log = data, use, log
    x = np.concatenate(parts)

    def p95(v):
        return float(np.quantile(abs(v),.95)) if len(v) else None

    terms = {name:dict(count=int(np.count_nonzero(x[:,j])), p95=p95(x[:,j]),
                       without=p95(x[:,-1]-x[:,j])) for j,name in enumerate(TERMS)}
    return dict(pairs=len(x), shipped=p95(x[:,-2]), hard=p95(x[:,-1]),
                pixel_max=worst, pair_max=check(x), terms=terms)


def verify(row, old, *, same_frames=True):
    for key in ("clip","scene","look","n"):
        if row[key]!=old[key]:
            raise ValueError((row["clip"],key))
    if row["n"]<50:
        return
    for key in ("shipped","hard"):
        expected = old[key]
        if (row["pairs"]!=expected["motion_pairs"] or
                (same_frames and row["pairs"] and abs(row[key]-expected["motion"])>1e-9)):
            raise ValueError((row["clip"],key,row[key],expected["motion"]))


def paired(*args):
    baseline = a.measure(*args)
    row = measure(*args)
    for key in ("shipped","hard"):
        if (row["pairs"] != baseline[key]["motion_pairs"] or
                (row["pairs"] and abs(row[key]-baseline[key]["motion"])>1e-9)):
            raise ValueError("Same-frame H14 discrepancy")
    return row


def historical(row, old):
    verify(row, old, same_frames=False)
    if row["n"]>=50:
        for key in ("shipped","hard"):

            row[key+"_drift"] = row[key]-old[key]["motion"] if row["pairs"] else None
        if row["pairs"]>=1000 and ((row["hard"]>row["shipped"]+.02) !=
                (old["hard"]["motion"]>old["shipped"]["motion"]+.02)):
            raise ValueError("Changed motion verdict")



def main(out):
    a.cv2.setNumThreads(1)
    if a.screen.digest(a.screen.b0.CLI)!=json.loads(a.REG.read_bytes())["cli_sha256"]:
        raise ValueError("Wrong native CLI")
    old = [json.loads(line) for line in BASE.read_text().splitlines()]
    a.summarize(old)
    out.mkdir()
    a.screen.dump(out/(a.screen.DEFAULT+".json"),dict(analytic=True,source_curve=a.screen.DEFAULT))
    jobs = list(enumerate(a.panel()))
    with (out/"rows.jsonl").open("x") as f, ThreadPoolExecutor(2) as pool:
        rows = (r for pair in pool.map(lambda job:a.run_scene(out,job,paired),jobs) for r in pair)
        for row, baseline in zip(rows,old,strict=True):
            historical(row,baseline)
            print(json.dumps(row,allow_nan=False),file=f,flush=True)
            print(row["clip"],flush=True)
    a.screen.dump(out/"verified.json",dict(registration=a.screen.digest(REG),
                  amendment=a.screen.digest(REG.with_name("h15a_replay_1_5.txt")), baseline=a.screen.digest(BASE),rows=a.screen.digest(out/"rows.jsonl")))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    main(parser.parse_args().out.resolve())
