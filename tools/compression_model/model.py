"""Step 25 (1.5): the compression model. Five frames of an 8-bit 4:2:0 decode in (the frame and two each side), the
centre frame's correction out, in the same YUV codes.

Input: (B, 15, H, W), each frame's Y, U, V in 8-bit code units / 255, chroma brought to full size by repeating each
sample (H and W multiples of 8). Output: (B, 3, H, W) added to the centre frame; the caller averages the chroma back to
4:2:0. The work is done at half size and below (pixel unshuffle): about 0.55 TMAC a 1080p frame, about 5 M weights
(evaluate.py times it on the GPU).
"""
from __future__ import annotations

import torch
from torch import nn
import torch.nn.functional as F

FRAMES = 5


class Res(nn.Module):
    def __init__(self, c: int):
        super().__init__()
        self.a = nn.Conv2d(c, c, 3, padding=1)
        self.b = nn.Conv2d(c, c, 3, padding=1)

    def forward(self, x):
        return x + self.b(F.leaky_relu(self.a(x), 0.1))


class Net(nn.Module):
    def __init__(self, c: int = 64, blocks: int = 2):
        super().__init__()
        cin = FRAMES * 3 * 4
        self.head = nn.Sequential(nn.Conv2d(cin, c, 3, padding=1), nn.LeakyReLU(0.1), *[Res(c) for _ in range(blocks)])
        self.down1 = nn.Sequential(nn.Conv2d(c, 2 * c, 3, stride=2, padding=1), nn.LeakyReLU(0.1), *[Res(2 * c) for _ in range(blocks)])
        self.down2 = nn.Sequential(nn.Conv2d(2 * c, 4 * c, 3, stride=2, padding=1), nn.LeakyReLU(0.1), *[Res(4 * c) for _ in range(blocks + 1)])
        self.up2 = nn.Sequential(nn.Conv2d(4 * c, 2 * c * 4, 1), nn.PixelShuffle(2))
        self.mid1 = nn.Sequential(nn.Conv2d(4 * c, 2 * c, 3, padding=1), nn.LeakyReLU(0.1), *[Res(2 * c) for _ in range(blocks)])
        self.up1 = nn.Sequential(nn.Conv2d(2 * c, c * 4, 1), nn.PixelShuffle(2))
        self.mid0 = nn.Sequential(nn.Conv2d(2 * c, c, 3, padding=1), nn.LeakyReLU(0.1), *[Res(c) for _ in range(blocks)])
        self.tail = nn.Sequential(nn.Conv2d(c, 3 * 4, 3, padding=1), nn.PixelShuffle(2))
        nn.init.zeros_(self.tail[0].weight)
        nn.init.zeros_(self.tail[0].bias)

    def forward(self, x):
        s0 = self.head(F.pixel_unshuffle(x, 2))
        s1 = self.down1(s0)
        s2 = self.down2(s1)
        u1 = self.mid1(torch.cat([self.up2(s2), s1], 1))
        u0 = self.mid0(torch.cat([self.up1(u1), s0], 1))
        return self.tail(u0)


def stack(y: torch.Tensor, uv: torch.Tensor) -> torch.Tensor:
    """y (B, 5, H, W), uv (B, 5, 2, H/2, W/2), both in 8-bit code units / 255 -> the model's (B, 15, H, W)."""
    b, f, h, w = y.shape
    uvf = uv.reshape(b, f * 2, h // 2, w // 2).repeat_interleave(2, 2).repeat_interleave(2, 3).reshape(b, f, 2, h, w)
    return torch.cat([y.unsqueeze(2), uvf], 2).reshape(b, f * 3, h, w)


def apply(net: Net, y: torch.Tensor, uv: torch.Tensor) -> tuple[torch.Tensor, torch.Tensor]:
    """The cleaned centre frame: Y (B, H, W) and 4:2:0 chroma (B, 2, H/2, W/2), in the inputs' units."""
    c = FRAMES // 2
    r = net(stack(y, uv)).float()
    out_y = y[:, c] + r[:, 0]
    out_uv = uv[:, c] + F.avg_pool2d(r[:, 1:3], 2)
    return out_y, out_uv
