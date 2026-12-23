"""Golden for the native ShadowCodeFilter (RC1, 19 Dec 2026): tools/t3/shadow_fir.py ShadowHistory, run unchanged
on a small deterministic sequence with still, moving, near-limit and cut frames. Writes native/tests/golden/shadow_filter.

    python tools/emit_shadow_filter_golden.py
"""
import json
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
OUT = REPO / "native" / "tests" / "golden" / "shadow_filter"
W2020 = np.array([0.2627, 0.6780, 0.0593])


class ShadowHistory:   # tools/t3/shadow_fir.py, verbatim but for the module-level W2020 (sc.W2020 there)
    def __init__(self):
        self.history = []

    def apply(self, rgb, code, cut=False):
        if cut or (self.history and self.history[-1][0].shape != code.shape):
            self.history.clear()
        y = rgb @ W2020
        log = np.log2(np.maximum(y, 1e-12))
        peak = code.max(-1)/65535.
        keep = (peak > .02) & (peak < 64/255) & (y > 0)
        total = log.copy()
        count = np.ones(y.shape, np.uint8)
        for old_code, old_log, valid in reversed(self.history):
            keep &= valid & np.all(code == old_code, axis=-1) & (np.abs(log-old_log) <= .5)
            total[keep] += old_log[keep]
            count[keep] += 1
        self.history = self.history[-1:] + [(code.copy(), log, y > 0)]
        out = rgb.copy()
        select = count > 1
        out[select] *= np.exp2(total[select]/count[select]-log[select])[:, None]
        return out


def frames(rng, n=7, h=12, w=16):
    base = rng.integers(0, 90, (h, w, 3)) * 257   # shadows and some above the 64-code limit
    base[0, :4] = 0                                # below the low limit
    codes, rgb = [], []
    for i in range(n):
        c = base.copy()
        moved = rng.random((h, w)) < 0.2           # the source changes here
        c[moved] = rng.integers(0, 90, (int(moved.sum()), 3)) * 257
        if i == 4:
            c[:] = rng.integers(0, 90, (h, w, 3)) * 257   # a cut
        base = c
        light = (c / 65535.0) ** 2.4 * 100 * np.exp2(rng.normal(0, 0.15, (h, w, 1)))   # per-frame flicker
        light[1, 1] = 0.0                                                             # a zero pixel
        light[2, 2] *= 4.0 if i % 2 else 1.0                                          # a jump over 0.5 stop
        codes.append(c.astype(np.uint16))
        rgb.append(light.astype(np.float32))
    return np.stack(codes), np.stack(rgb)


def main():
    rng = np.random.default_rng(20261219)
    codes, rgb = frames(rng)
    cuts = [4]
    f = ShadowHistory()
    out = np.stack([f.apply(rgb[i], codes[i], i in cuts) for i in range(len(rgb))])
    OUT.mkdir(parents=True, exist_ok=True)
    np.save(OUT / "codes.npy", codes)
    np.save(OUT / "rgb.npy", rgb)
    np.save(OUT / "out.npy", out.astype(np.float32))
    changed = [int(np.any(out[i] != rgb[i], axis=-1).sum()) for i in range(len(rgb))]
    (OUT / "case.json").write_text(json.dumps({"cuts": cuts, "changed": changed, "seed": 20261219}, indent=1) + "\n",
                                   encoding="utf-8", newline="\n")
    print(changed)


if __name__ == "__main__":
    sys.exit(main())
