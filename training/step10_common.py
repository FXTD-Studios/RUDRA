"""1.5 Step 10: the constants and helpers the model, the data and the tools share (no torch here)."""
from __future__ import annotations

KNEE = 165.0 / 255.0          # the BT.1886 shoulder's knee (core/source_curve.hpp kShoulderKneeCode)
SHOULDER_STOPS = 2.0          # its stops at white (kShoulderStops)
WINDOW = 5                    # frames the model sees, the rebuilt one in the middle
MAX_GAIN_STOPS = 4.0          # the most the model may add above the analytic master
WHITE_NITS = 203.0            # diffuse white


def window_of(frames: list, centre: int, size: int = WINDOW) -> list:
    """The frames around centre, mirrored at the ends (a still: the same frame size times)."""
    n, k = len(frames), size // 2
    out = []
    for i in range(centre - k, centre + k + 1):
        j = i
        if n == 1:
            j = 0
        else:
            while j < 0 or j >= n:
                j = -j if j < 0 else 2 * (n - 1) - j
        out.append(frames[j])
    return out
