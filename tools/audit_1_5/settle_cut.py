import os
REPO = os.environ.get('RUDRA_REPO', os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..')))   # this checkout
import sys, numpy as np
sys.path.insert(0, REPO)
from rudra.genfill.settle import AlphaSettle
H, W = 4, 4
s = AlphaSettle()                     # shipped beta 0.25
codes = np.full((H, W, 3), 255, np.uint8)      # a blown window, clipped in both shots at the same place
master = np.full((H, W, 3), 1.0, np.float32)
fill_A, fill_B = np.full((H, W, 3), 3.0, np.float32), np.full((H, W, 3), 3.0, np.float32)
rows = []
for t in range(12):
    a = np.full((H, W), 0.9 if t < 6 else 0.1, np.float32)   # shot A fills strongly, shot B (after the cut at t=6) weakly
    out = (1 - a[..., None]) * master + a[..., None] * (fill_A if t < 6 else fill_B)
    o2, a2 = s.apply(codes, master, out, a)
    rows.append((t, float(a[0, 0]), float(a2[0, 0])))
print("t  model_alpha  written_alpha   (cut between t=5 and t=6; source codes 255 on both sides)")
for t, a, b in rows: print(f"{t:2d}  {a:.2f}         {b:.3f}")
