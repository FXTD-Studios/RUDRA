import os
REPO = os.environ.get('RUDRA_REPO', os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..')))   # this checkout
import sys, json, numpy as np
sys.path.insert(0, os.path.join(REPO, 'tools')); sys.path.insert(0, REPO)
import step16_curves as sc
import colour
tab = np.array(json.load(open(os.path.join(REPO, 'configs/source_menu_tables_1_5.json')))['tables']['aces2_sdr'])
M709_2020 = colour.matrix_RGB_to_RGB(colour.RGB_COLOURSPACES['ITU-R BT.709'], colour.RGB_COLOURSPACES['ITU-R BT.2020'])
M1 = np.array([[1688, 2146, 262], [683, 2951, 462], [99, 309, 3688]]) / 4096
M2 = np.array([[2048, 2048, 0], [6610, -13613, 7003], [17933, -17390, -543]]) / 4096
def pq(L):
    m1, m2, c1, c2, c3 = 2610/16384, 2523/32, 3424/4096, 2413/128, 2392/128
    y = np.clip(L / 10000.0, 0, 1) ** m1
    return ((c1 + c2 * y) / (1 + c3 * y)) ** m2
def ictcp(rgb709_nits):
    lms = (M1 @ (M709_2020 @ rgb709_nits.T)).T
    return (M2 @ pq(np.maximum(lms, 0)).T).T
def hue(rgb709_nits):
    i = ictcp(rgb709_nits); return np.degrees(np.arctan2(i[:, 2], i[:, 1])), i[:, 0], np.hypot(i[:, 1], i[:, 2])
def bt709_inv_oetf(v): return np.where(v < 0.081, v / 4.5, ((v + 0.099) / 1.099) ** (1 / 0.45))
def bt709_oetf(x): return np.where(x < 0.018, 4.5 * x, 1.099 * x ** 0.45 - 0.099)
def per_channel_aces2(code):   # source_curve.cpp inverse_video_table, per channel
    read = bt709_inv_oetf(code)
    pos = np.clip(bt709_oetf(np.clip(read, 0, 1)), 0, 1) * 255
    i = np.minimum(pos.astype(int), 254); f = pos - i
    return np.exp2(tab[i] + (tab[i + 1] - tab[i]) * f)
def shoulder_log2(c): t = np.clip((c - 165/255) / (1 - 165/255), 0, 1); return 2.0 * t ** 3
def per_channel_shoulder(code):   # inverse_bt1886_shoulder with own codes (display clamped 0.995)
    read = bt709_inv_oetf(code); c = bt709_oetf(np.clip(read, 0, 0.995)); return c ** 2.4 * np.exp2(shoulder_log2(c))
def hue_keep(code, v):   # shoulder_hue_keep (blend 0.5), skin weight ignored (non-skin colours below)
    c = bt709_oetf(np.clip(bt709_inv_oetf(code), 0, 0.995)); top = c.max(-1, keepdims=True)
    w = v * np.exp2(0.5 * (shoulder_log2(top) - shoulder_log2(c)))
    y = lambda x: x @ np.array([0.2126, 0.7152, 0.0722])
    return w * (y(v) / y(w))[:, None]
codes8 = np.array([[255, 128, 0], [255, 60, 30], [255, 220, 0], [40, 255, 40], [60, 140, 255], [255, 0, 200], [200, 230, 255], [250, 245, 160]], float)
names = ['orange', 'red', 'yellow', 'green', 'sky blue', 'magenta', 'pale blue', 'pale yellow']
code = codes8 / 255.0
sdr_disp = code ** 2.4 * 100.0                                       # what the SDR viewer showed (BT.1886, 100 nits)
exact = sc.invert(code[None], sc.parse_candidate('aces2'))[0] * 203.0  # OpenColorIO's own inverse of the view, nits
pc = per_channel_aces2(code) * 203.0
sh = per_channel_shoulder(code) * 203.0
shk = hue_keep(code, per_channel_shoulder(code)) * 203.0
h0, I0, C0 = hue(sdr_disp)
print(f"{'colour':12s} {'SDR hue':>8s} | dHue vs SDR (deg): {'ACES2 exact':>11s} {'ACES2 per-ch':>12s} {'shoulder':>9s} {'shoulder+keep':>13s} | Y nits exact/per-ch")
for k in range(len(names)):
    row = []
    for X in (exact, pc, sh, shk):
        h, _, _ = hue(X[k:k+1]); d = (h[0] - h0[k] + 180) % 360 - 180; row.append(d)
    Y = lambda X: float(X[k] @ np.array([0.2126, 0.7152, 0.0722]))
    print(f"{names[k]:12s} {h0[k]:8.1f} | {row[0]:11.1f} {row[1]:12.1f} {row[2]:9.1f} {row[3]:13.1f} | {Y(exact):8.0f} / {Y(pc):8.0f}")

print()
W = 11.2
def reinhard_inv(d): d = np.clip(d, 0, 0.995); a = 1 / W**2; b = 1 - d; return (-b + np.sqrt(b*b + 4*a*d)) / (2*a)
srgb_lin = lambda v: np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4)
skin = np.array([[255, 205, 175], [245, 190, 160]], float) / 255
for nm, c in (('skin hl 255,205,175', skin[0:1]), ('skin hl 245,190,160', skin[1:2])):
    h0s, _, _ = hue(c ** 2.4 * 100)
    shs = per_channel_shoulder(c) * 203
    print(f"{nm}: shoulder (no keep on skin) dHue {((hue(shs)[0][0]-h0s[0]+180)%360-180):+.1f} deg")
code = codes8 / 255.0
rh = reinhard_inv(srgb_lin(code)) * 203
h0r, _, _ = hue(srgb_lin(code) * 100)
for k in range(len(names)):
    d = (hue(rh[k:k+1])[0][0] - h0r[k] + 180) % 360 - 180
    print(f"Reinhard per channel {names[k]:12s} dHue {d:+6.1f} deg, Y {float(rh[k] @ np.array([0.2126,0.7152,0.0722])):7.0f} nits")
print("ACES2 per-channel table at codes 230..255 (x diffuse white):", [round(float(2**tab[c]),1) for c in (230, 240, 245, 250, 252, 253, 254, 255)])
