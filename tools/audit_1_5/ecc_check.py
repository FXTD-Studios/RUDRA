import os
REPO = os.environ.get('RUDRA_REPO', os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..')))   # this checkout
import sys, numpy as np, cv2
sys.path.insert(0, os.path.join(REPO, 'tools')); sys.path.insert(0, REPO)
import step26b_reflection_shot as m
rng = np.random.default_rng(0)
H, W = 540, 960
# textured linear scene, larger than frame so we can crop shifted views
big = cv2.GaussianBlur(rng.random((H + 200, W + 200)).astype(np.float32), (0, 0), 3)
big = np.repeat((0.02 + big * 0.8)[..., None], 3, -1)
def view(ox, oy):  # frame whose pixel (x,y) shows big(x+ox, y+oy)
    return big[100 + oy:100 + oy + H, 100 + ox:100 + ox + W].copy()
ft = view(0, 0)
for (ox, oy) in [(7, 3), (-12, 5), (20, -9)]:
    fk = view(ox, oy)  # content at t's x appears in k at x - (ox,oy)
    # phaseCorrelate sign
    (dx, dy), resp = cv2.phaseCorrelate(m._prep(ft).astype(np.float64), m._prep(fk).astype(np.float64))
    Hm, cc = m.align(m._prep(ft), m._prep(fk))
    # expected: t coords x map to k coords x - (ox, oy)
    p = Hm @ np.array([100.0, 100.0, 1.0]); p = p[:2] / p[2]
    warped = cv2.warpPerspective(fk, Hm, (W, H), flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP,
                                 borderMode=cv2.BORDER_CONSTANT, borderValue=(np.nan, np.nan, np.nan))
    ok = np.isfinite(warped).all(-1)
    err = np.abs(warped[ok] - ft[ok]).mean()
    print(f"shift k=t+({ox},{oy}) half-res phaseCorr=({dx:+.2f},{dy:+.2f}) [expect ({-ox/2:+.1f},{-oy/2:+.1f})]  "
          f"H maps t(100,100)->k({p[0]:.2f},{p[1]:.2f}) [expect ({100-ox},{100-oy})] ecc={cc:.4f} "
          f"aligned |err|={err:.5f} vs unaligned {np.abs(fk-ft).mean():.5f}; NaN border px={int((~ok).sum())}")
