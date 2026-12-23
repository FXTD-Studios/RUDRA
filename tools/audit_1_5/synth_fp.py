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
print("E1 static camera, static scene, temporal noise (code-domain Gaussian), no glass")
base = texture(H, W, 1, lo=0.01, hi=1.2)
c0 = enc(base).astype(np.float32)
for sig in (0.0, 0.5, 1.0, 2.0, 3.0):
    cl = [np.clip(np.round(c0 + rng.normal(0, sig, c0.shape)), 0, 255).astype(np.uint8) for _ in range(N)]
    on, med, per, _, _, _ = run(cl)
    print(f"   noise sigma {sig:3.1f} codes: on={on} ecc_med={med:.3f}  mean change {per.mean():.3f} stop "
          f"(first/last 8 frames {np.r_[per[:8], per[-8:]].mean():.3f}, middle {per[8:-8].mean():.3f})")

print("E2 static scene, slow fade-in of +1 code per frame (no noise), no glass: hold-Base drift")
cl = [np.clip(c0 * 0.6 + t, 0, 255).astype(np.uint8) for t in range(N)]
on, med, per, _, _, _ = run(cl)
print(f"   on={on} mean change by frame: " + " ".join(f"{v:.2f}" for v in per[::6]) + f"  (max {per.max():.2f} stop)")
cl = [np.clip(c0 * 0.6 + 2 * t, 0, 255).astype(np.uint8) for t in range(N)]
on, med, per, _, _, _ = run(cl)
print(f"   +2 codes/frame: on={on} mean change by frame: " + " ".join(f"{v:.2f}" for v in per[::6]) + f"  (max {per.max():.2f})")
cl = [np.clip(c0 * 0.6 + 3 * t, 0, 255).astype(np.uint8) for t in range(N)]
on, med, per, _, _, _ = run(cl)
print(f"   +3 codes/frame (above the still limit): on={on} mean change by frame: " + " ".join(f"{v:.2f}" for v in per[::6]))

print("E3 static camera, static background, a moving object (no glass)")
bg = texture(H, W, 2, lo=0.05, hi=0.35)
yy, xx = np.mgrid[0:H, 0:W]
for label, val in (("bright object", 1.2), ("dark object", 0.005)):
    cl = []; masks = []
    for t in range(N):
        cx = 140 + 4 * t
        disc = ((xx - cx) ** 2 + (yy - H / 2) ** 2) < 30 ** 2
        f = bg.copy(); f[disc] = val
        cl.append(enc(f)); masks.append(disc)
    on, med, per, Ss, frames, inside = run(cl, return_S=True)
    t = N // 2
    disc = masks[t] & inside
    trail = np.zeros_like(disc)
    for k in range(t - 8, t + 9):
        trail |= masks[k]
    trail &= ~masks[t] & inside
    B = frames[t] - Ss[t]
    d = np.abs(np.log2(lum(B)) - np.log2(lum(frames[t])))
    print(f"   {label}: on={on} ecc_med={med:.3f}; frame {t}: on the object mean change {d[disc].mean():.2f} stop, "
          f"share of object pixels removed >1 stop {(d[disc] > 1).mean():.0%}; on its path (object absent now) {d[trail].mean():.2f} stop; "
          f"static background elsewhere {d[inside & ~disc & ~trail].mean():.3f}")

print("E4 static camera, a flickering light region (flame-like random gain 0.6-1.4 per frame), no glass")
reg = ((xx - W / 2) ** 2 / 60 ** 2 + (yy - H / 2) ** 2 / 40 ** 2) < 1
cl = []
for t in range(N):
    g = rng.uniform(0.6, 1.4)
    f = bg.copy(); f[reg] = np.clip(bg[reg] * 4 * g, 0, 4)
    cl.append(enc(f))
on, med, per, Ss, frames, inside = run(cl, return_S=True)
t = N // 2; B = frames[t] - Ss[t]
d = np.abs(np.log2(lum(B)) - np.log2(lum(frames[t])))
print(f"   on={on} ecc_med={med:.3f}; flicker region mean change {np.mean([np.abs(np.log2(lum(frames[k]-Ss[k]))-np.log2(lum(frames[k])))[reg & inside].mean() for k in range(8, N-8)]):.2f} stop; "
      f"elsewhere {d[inside & ~reg].mean():.3f}")

print("E5 parallax: static textured background, a textured foreground plane over 45 % of the frame sliding 3 px/frame")
fg = texture(H, W + 200, 3, lo=0.05, hi=1.0, sigma=1.5)
band = (yy > H * 0.3) & (yy < H * 0.75)
cl = []
for t in range(N):
    f = texture(H, W, 4, lo=0.05, hi=1.0, sigma=1.5).copy()
    f[band] = fg[:, 3 * t:3 * t + W][band]
    cl.append(enc(f))
on, med, per, Ss, frames, inside = run(cl, return_S=True)
t = N // 2; B = frames[t] - Ss[t]
d = np.abs(np.log2(lum(B)) - np.log2(lum(frames[t])))
print(f"   on={on} ecc_med={med:.3f}; moving plane mean change {d[band & inside].mean():.2f} stop (pixels >0.1 stop {(d[band & inside] > .1).mean():.0%}); "
      f"static plane {d[~band & inside].mean():.3f}")

print("E6 shot-check discontinuity and trim dependence (no glass needed: the decision itself)")
# a clip whose first half is a slow pan (aligns) and second half shakes with blur (ECC drops)
big = texture(H + 120, W + 120, 5, lo=0.02, hi=1.0, sigma=2.0)
cl = []
for t in range(60):
    if t < 30: ox, oy = 60 + t, 60
    else:
        ox, oy = 60 + int(rng.integers(-55, 56)), 60 + int(rng.integers(-55, 56))
    f = big[oy:oy + H, ox:ox + W].copy()
    if t >= 30: f = cv2.GaussianBlur(f, (0, 0), 6)
    cl.append(enc(f))
for lo, hi in ((0, 60), (0, 30), (0, 40), (0, 45), (10, 50)):
    sub = cl[lo:hi]
    frames = {i: m.lin_of(c) for i, c in enumerate(sub)}
    cache = m.all_pairs({i: m._prep(f) for i, f in frames.items()}, m.SET['radius'], {})
    on, med = m.shot_is_on(cache)
    print(f"   trim [{lo},{hi}): median ECC {med:.3f} -> Shot mode {'ON' if on else 'OFF (S=0 for every frame, frame 10 included)'}")
