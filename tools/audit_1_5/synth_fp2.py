import os
REPO = os.environ.get('RUDRA_REPO', os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..')))   # this checkout
import sys, numpy as np, cv2
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from synth_helpers import *  # noqa
yy, xx = np.mgrid[0:H, 0:W]
# a busy, high-contrast static background (like a real interior) so the background dominates the alignment
bgh = texture(H, W, 11, lo=0.01, hi=1.0, sigma=1.2)
print("E3b static camera, busy background, bright object (r=18 px) crossing at 4 px/frame, no glass")
cl, masks = [], []
for t in range(N):
    disc = ((xx - (120 + 4 * t)) ** 2 + (yy - H / 2) ** 2) < 18 ** 2
    f = bgh.copy(); f[disc] = 1.5
    cl.append(enc(f)); masks.append(disc)
frames = {i: m.lin_of(c) for i, c in enumerate(cl)}
cache = m.all_pairs({i: m._prep(f) for i, f in frames.items()}, m.SET['radius'], {})
on, med = m.shot_is_on(cache)
dev = [np.abs(Hm - np.eye(3)).max() for (Hm, cc) in cache.values() if Hm is not None]
print(f"   on={on} ecc_med={med:.3f}; homography deviation from identity: median {np.median(dev):.4f}, max {np.max(dev):.4f}")
on, med, per, Ss, frames, inside = run(cl, return_S=True)
t = N // 2; B = frames[t] - Ss[t]
d = np.abs(np.log2(lum(B)) - np.log2(lum(frames[t])))
disc = masks[t] & inside
print(f"   frame {t}: the object itself mean change {d[disc].mean():.2f} stop, {(d[disc] > 1).mean():.0%} of its pixels darkened >1 stop "
      f"(object luminance {lum(frames[t])[disc].mean():.2f} -> {lum(B)[disc].mean():.2f}); static background {d[inside & ~disc].mean():.3f}")

print("E3c the E3 dark-object case: what the moving object does to the alignment of a static background")
bg = texture(H, W, 2, lo=0.05, hi=0.35)
cl = []
for t in range(N):
    disc = ((xx - (140 + 4 * t)) ** 2 + (yy - H / 2) ** 2) < 30 ** 2
    f = bg.copy(); f[disc] = 0.005
    cl.append(enc(f))
frames = {i: m.lin_of(c) for i, c in enumerate(cl)}
cache = m.all_pairs({i: m._prep(f) for i, f in frames.items()}, m.SET['radius'], {})
on, med = m.shot_is_on(cache)
shifts = []
for (tt, k), (Hm, cc) in cache.items():
    if Hm is None: continue
    p = Hm @ np.array([W / 2, H / 2, 1.0]); shifts.append(np.hypot(p[0] / p[2] - W / 2, p[1] / p[2] - H / 2))
print(f"   on={on} ecc_med={med:.3f}; camera is static, yet the fitted homographies move the frame centre by median {np.median(shifts):.2f} px, p90 {np.quantile(shifts, .9):.2f} px")

print("E5b parallax: busy static background; a textured foreground band over 25 % of the frame sliding 3 px/frame")
fg = texture(H, W + 200, 3, lo=0.05, hi=1.0, sigma=1.5)
band = (yy > H * 0.55) & (yy < H * 0.80)
cl = []
for t in range(N):
    f = bgh.copy(); f[band] = fg[:, 3 * t:3 * t + W][band]
    cl.append(enc(f))
on, med, per, Ss, frames, inside = run(cl, return_S=True)
t = N // 2; B = frames[t] - Ss[t]
d = np.abs(np.log2(lum(B)) - np.log2(lum(frames[t])))
print(f"   on={on} ecc_med={med:.3f}; moving band mean change {d[band & inside].mean():.2f} stop ({(d[band & inside] > .1).mean():.0%} of its pixels >0.1 stop); "
      f"static background {d[~band & inside].mean():.3f}")

print("E6b shot check: frame 10's result depends on where the shot is trimmed")
big = texture(H + 120, W + 120, 5, lo=0.02, hi=1.0, sigma=2.0)
g = np.random.default_rng(3)
cl = []
for t in range(70):
    if t < 30: f = big[60:60 + H, 30 + 2 * t:30 + 2 * t + W].copy()      # a slow pan
    else: f = texture(H, W, 1000 + t, lo=0.02, hi=1.0, sigma=2.0)          # strobing / flash frames: nothing lines up
    cl.append(enc(f))
for lo_, hi_ in ((0, 70), (0, 40), (0, 30)):
    sub = cl[lo_:hi_]
    fr = {i: m.lin_of(c) for i, c in enumerate(sub)}
    cache = m.all_pairs({i: m._prep(f) for i, f in fr.items()}, m.SET['radius'], {})
    on, med = m.shot_is_on(cache)
    print(f"   clip frames [{lo_},{hi_}): median ECC {med:.3f} -> Shot mode {'ON' if on else 'OFF: S = 0 on every frame, frames 0-29 included'}")
