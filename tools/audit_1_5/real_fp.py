"""Independent re-run of Step 26b (as registered, settings unchanged) on the real check shots (no glass in any).
Uses the tool's own functions. Measures: median ECC/on, Meter T p95 master vs amount 0.5, and at amount 0 (Base)
the mean |log2 Y_Base - log2 Y_master| inside the centred window (wm > 0.99) + share of pixels changed > 0.1 stop,
plus a decomposition of where the change comes from. Alignments cached per shot."""
import os
REPO = os.environ.get('RUDRA_REPO', os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..')))   # this checkout

import sys, json, pickle, time
from pathlib import Path
import numpy as np, cv2
REPO = Path(REPO)
sys.path.insert(0, str(REPO / 'tools')); sys.path.insert(0, str(REPO))
import step26b_reflection_shot as m
from step10_flicker import Meter, frames as movie_frames
CACHE = Path(os.environ.get('AUDIT_OUT', 'audit_out')) / 'cache'; CACHE.mkdir(parents=True, exist_ok=True)
OUTD = Path(os.environ.get('AUDIT_OUT', 'audit_out')) / 'out'; OUTD.mkdir(parents=True, exist_ok=True)

def run(movie: str, width=960):
    stem = Path(movie).stem
    t0 = time.time()
    codes = [c.copy() for c in movie_frames(Path(movie), width)]
    n = len(codes)
    cp = CACHE / f'{stem}.pkl'
    if cp.exists():
        cache = pickle.loads(cp.read_bytes())
    else:
        preps = {i: m._prep(m.lin_of(c)) for i, c in enumerate(codes)}
        cache = m.all_pairs(preps, m.SET['radius'], {})
        cp.write_bytes(pickle.dumps(cache))
    on, med = m.shot_is_on(cache)
    r = m.SET['radius']
    frames = {i: m.lin_of(c) for i, c in enumerate(codes)}
    cd = {i: c for i, c in enumerate(codes)}
    h, w = codes[0].shape[:2]
    sp = m.Split(w, h, m.CENTRE)
    inside = sp.wm > 0.99
    lum = lambda x: np.maximum(x @ m.Y709, 1e-6)
    mt, ht = Meter(), Meter()
    per = []
    cls_sum = np.zeros(3); cls_cnt = np.zeros(3)
    for t in range(n):
        nb = range(t - r, min(t + r, n - 1) + 1)
        S = sp.S(frames, cd, t, cache, nb) if on else np.zeros_like(frames[t])
        mt.add(cd[t], frames[t]); ht.add(cd[t], frames[t] - 0.5 * S)
        mm, b = frames[t], frames[t] - S
        dl = np.abs(np.log2(lum(b)) - np.log2(lum(mm)))[inside]
        nvalid = sum(1 for k in nb if k != t and 0 <= k < n and cache[(t, k)][0] is not None and cache[(t, k)][1] >= m.SET['pair_ecc_min'])
        # classify pixels by how much the lined-up neighbours' codes differ from frame t's (8-bit, max channel)
        ct = cd[t].astype(np.float32)
        dev = np.zeros(ct.shape[:2], np.float32)
        for k in nb:
            if k == t or not (0 <= k < n): continue
            Hm, cc = cache[(t, k)]
            if Hm is None or cc < m.SET['pair_ecc_min']: continue
            wk = cv2.warpPerspective(cd[k].astype(np.float32), Hm, (w, h), flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP,
                                     borderMode=cv2.BORDER_CONSTANT, borderValue=(np.nan,) * 3)
            dk = np.nan_to_num(np.abs(wk - ct).max(-1), nan=0.0)
            dev = np.maximum(dev, dk)
        dvi = dev[inside]
        cls = np.where(dvi <= 3, 0, np.where(dvi <= 12, 1, 2))
        for c in range(3):
            sel = cls == c
            cls_sum[c] += dl[sel].sum(); cls_cnt[c] += sel.sum()
        per.append({'t': t, 'nvalid': nvalid, 'mean': float(dl.mean()), 'share01': float((dl > 0.1).mean())})
    tm, _ = mt.p95(); th, _ = ht.p95()
    tot = cls_sum.sum()
    res = {'shot': stem, 'frames': n, 'on': bool(on), 'ecc_median': round(med, 3), 'T_master': tm, 'T_half': th,
           'base_mean_change': float(np.mean([p['mean'] for p in per])),
           'base_share_gt_0p1': float(np.mean([p['share01'] for p in per])),
           'edge8_mean': float(np.mean([p['mean'] for p in per[:8] + per[-8:]])) if n > 24 else None,
           'middle_mean': float(np.mean([p['mean'] for p in per[8:-8]])) if n > 24 else None,
           'class_pixel_share': (cls_cnt / cls_cnt.sum()).round(3).tolist(),
           'class_change_share': (cls_sum / tot).round(3).tolist() if tot > 0 else None,
           'class_mean_change': (cls_sum / np.maximum(cls_cnt, 1)).round(3).tolist(),
           'secs': round(time.time() - t0)}
    (OUTD / f'{stem}.json').write_text(json.dumps({'summary': res, 'per_frame': per}))
    print(json.dumps(res), flush=True)
    return res

if __name__ == '__main__':
    from concurrent.futures import ProcessPoolExecutor
    movies = sys.argv[1:]
    with ProcessPoolExecutor(2) as ex:
        for _ in ex.map(run, movies):
            pass
