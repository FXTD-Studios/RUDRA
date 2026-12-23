"""1.5 Step 10: the time-aware residual on the analytic inverse (configs/experiments/
step10_time_aware_residual_1_5.json).

The analytic route stays the picture: the 1.5 default Source (BT.1886 shoulder, core/source_curve.cpp) turns the SDR
codes into scene light. The network adds only a gain, in log2 stops, per pixel, above the shoulder's knee (code 165
of max(R, G, B)): exactly zero below it, by construction, so the picture below SDR white is the analytic one bit for
bit. The gain is the same for R, G and B (hue kept). The network sees a window of frames around the one it rebuilds
(Step 10's "never one frame alone"); a still is a window of one frame repeated.

    hdr = analytic_shoulder(codes[t]) * 2 ** (gain(codes[t-k .. t+k]) * knee_weight(codes[t]))
"""
from __future__ import annotations

import torch
import torch.nn as nn
import torch.nn.functional as F

import sys
from pathlib import Path

if str(Path(__file__).resolve().parents[1]) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from training.step10_common import KNEE, MAX_GAIN_STOPS, SHOULDER_STOPS, WHITE_NITS, WINDOW, window_of  # noqa: E402,F401
# BT.709 -> BT.2020, linear light (ITU-R BT.2087)
M709_2020 = torch.tensor([[0.6274, 0.3293, 0.0433], [0.0691, 0.9195, 0.0114], [0.0164, 0.0880, 0.8956]])
W2020 = torch.tensor([0.2627, 0.6780, 0.0593])


def knee_weight(codes: torch.Tensor) -> torch.Tensor:
    """(B, 3, H, W) codes 0..1 -> (B, 1, H, W): 0 at and below the knee, a smoothstep to 1 at white."""
    m = codes.amax(1, keepdim=True)
    t = ((m - KNEE) / (1.0 - KNEE)).clamp(0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def analytic_shoulder(codes: torch.Tensor) -> torch.Tensor:
    """(B, 3, H, W) BT.709 display codes -> BT.2020 scene light in nits: BT.1886 (gamma 2.4) times 2^(2 t^3) above
    code 165, per channel, as the app's Source = BT.1886 shoulder (core/source_curve.cpp forward_bt1886_shoulder)."""
    c = codes.clamp(0.0, 1.0)
    t = ((c - KNEE) / (1.0 - KNEE)).clamp(0.0, 1.0)
    disp = c.pow(2.4) * torch.exp2(SHOULDER_STOPS * t ** 3)
    m = M709_2020.to(codes)
    return torch.einsum("ij,bjhw->bihw", m, disp) * WHITE_NITS


def luminance(rgb2020: torch.Tensor) -> torch.Tensor:
    return torch.einsum("c,bchw->bhw", W2020.to(rgb2020), rgb2020).unsqueeze(1)


def _block(cin: int, cout: int) -> nn.Sequential:
    return nn.Sequential(nn.Conv2d(cin, cout, 3, padding=1), nn.GELU(), nn.Conv2d(cout, cout, 3, padding=1), nn.GELU())


class Step10Net(nn.Module):
    """A small U-Net. Each frame of the window goes through one shared encoder; the window's features are fused by a
    1x1 convolution over the frames (order kept); the decoder predicts the centre frame's gain."""

    def __init__(self, window: int = WINDOW, width: int = 32, n_curves: int = 1):
        super().__init__()
        self.window, self.n_curves = window, n_curves
        w = width
        self.stem = _block(3 + 1, w)                       # codes + the analytic log2 luminance (scaled)
        self.fuse = nn.Conv2d(w * window + n_curves, w, 1)
        self.d1, self.d2, self.d3 = _block(w, 2 * w), _block(2 * w, 4 * w), _block(4 * w, 4 * w)
        self.u2, self.u1, self.u0 = _block(8 * w, 2 * w), _block(4 * w, w), _block(2 * w, w)
        self.head = nn.Conv2d(w, 1, 3, padding=1)
        nn.init.zeros_(self.head.weight)                    # starts as the analytic route: gain 0 everywhere
        nn.init.zeros_(self.head.bias)

    def forward(self, window_codes: torch.Tensor, curve: torch.Tensor | None = None) -> torch.Tensor:
        """window_codes (B, T, 3, H, W), the centre frame at T // 2; curve (B, n_curves) one-hot (default: the
        first, BT.1886 shoulder). Returns the gain in stops (B, 1, H, W), zero below the knee."""
        b, t, _, h, w = window_codes.shape
        if t != self.window:
            raise ValueError(f"the window has {t} frames, the model {self.window}")
        flat = window_codes.reshape(b * t, 3, h, w)
        y = luminance(analytic_shoulder(flat)).clamp_min(1e-4)
        feats = self.stem(torch.cat([flat, (torch.log2(y) - 4.0) / 4.0], 1)).reshape(b, -1, h, w)
        if curve is None:
            curve = window_codes.new_zeros(b, self.n_curves)
            curve[:, 0] = 1.0
        f0 = self.fuse(torch.cat([feats, curve[:, :, None, None].expand(b, self.n_curves, h, w)], 1))
        f1 = self.d1(F.avg_pool2d(f0, 2))
        f2 = self.d2(F.avg_pool2d(f1, 2))
        f3 = self.d3(F.avg_pool2d(f2, 2))
        up = lambda x, ref: F.interpolate(x, size=ref.shape[-2:], mode="bilinear", align_corners=False)
        g2 = self.u2(torch.cat([up(f3, f2), f2], 1))
        g1 = self.u1(torch.cat([up(g2, f1), f1], 1))
        g0 = self.u0(torch.cat([up(g1, f0), f0], 1))
        gain = MAX_GAIN_STOPS * torch.tanh(self.head(g0))
        return gain * knee_weight(window_codes[:, t // 2])

    def hdr(self, window_codes: torch.Tensor, curve: torch.Tensor | None = None) -> torch.Tensor:
        """The centre frame's HDR, BT.2020 nits: the analytic master times 2^gain."""
        centre = window_codes[:, window_codes.shape[1] // 2]
        return analytic_shoulder(centre) * torch.exp2(self.forward(window_codes, curve))

