"""Controlled no-glass scenes run through Step 26b's own Split (settings as registered). Each isolates one mechanism.
Window = the tool's CENTRE window; amount 0 (Base). Reports mean |dlog2 Y| inside the window (tool's V2 metric)."""
import os
REPO = os.environ.get('RUDRA_REPO', os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..')))   # this checkout

import sys, numpy as np, cv2
sys.path.insert(0, os.path.join(REPO, 'tools')); sys.path.insert(0, REPO)
import step26b_reflection_shot as m
import step24_glass_composites as gc
H, W = 270, 480
rng = np.random.default_rng(7)
lum = lambda x: np.maximum(x @ m.Y709, 1e-6)

def texture(h, w, seed, lo=0.05, hi=0.9, sigma=2.0):
    g = np.random.default_rng(seed)
    t = cv2.GaussianBlur(g.random((h, w)).astype(np.float32), (0, 0), sigma)
    t = (t - t.min()) / (t.max() - t.min())
    rgb = np.stack([t, cv2.GaussianBlur(g.random((h, w)).astype(np.float32), (0, 0), 6) * 0.3 + 0.7 * t, t ** 1.2], -1)
    return (lo + (hi - lo) * rgb).astype(np.float32)

def run(codes_list, window=m.CENTRE, return_S=False):
    frames = {i: m.lin_of(c) for i, c in enumerate(codes_list)}
    codes = {i: c for i, c in enumerate(codes_list)}
    cache = m.all_pairs({i: m._prep(f) for i, f in frames.items()}, m.SET['radius'], {})
    on, med = m.shot_is_on(cache)
    h, w = codes_list[0].shape[:2]
    sp = m.Split(w, h, window)
    inside = sp.wm > 0.99
    n = len(frames); per = []; Ss = []
    for t in range(n):
        nb = range(max(0, t - m.SET['radius']), min(n, t + m.SET['radius'] + 1))
        S = sp.S(frames, codes, t, cache, nb) if on else np.zeros_like(frames[t])
        b = frames[t] - S
        per.append(float(np.abs(np.log2(lum(b)) - np.log2(lum(frames[t])))[inside].mean()))
        if return_S: Ss.append(S)
    return on, med, np.array(per), (Ss if return_S else None), frames, inside

def enc(lin): return gc.to_sdr(lin)

N = 49
