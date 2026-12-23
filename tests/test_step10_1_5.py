"""1.5 Step 10: the time-aware residual's contract (training/step10_model.py)."""
import pytest

from training.step10_common import WINDOW, window_of

torch = pytest.importorskip("torch")
from training.step10_model import Step10Net, analytic_shoulder, knee_weight  # noqa: E402


def test_windows_mirror_at_the_ends_and_repeat_a_still():
    seq = list(range(9))
    assert window_of(seq, 0) == [2, 1, 0, 1, 2]
    assert window_of(seq, 8) == [6, 7, 8, 7, 6]
    assert window_of(seq, 4) == [2, 3, 4, 5, 6]
    assert window_of(["s"], 0) == ["s"] * WINDOW


def test_it_starts_as_the_analytic_route_and_never_touches_below_the_knee():
    torch.manual_seed(0)
    net = Step10Net(width=8)
    codes = torch.rand(2, WINDOW, 3, 32, 32)
    assert torch.equal(net(codes), torch.zeros(2, 1, 32, 32))           # gain 0 at the start
    with torch.no_grad():
        net.head.bias.fill_(0.5)                                         # any trained state ...
    g = net(codes)
    below = knee_weight(codes[:, WINDOW // 2]) == 0
    assert below.any() and torch.all(g[below] == 0)                       # ... is exactly 0 below the knee
    centre = codes[:, WINDOW // 2]
    hdr = net.hdr(codes)
    assert torch.allclose(hdr * below, analytic_shoulder(centre) * below)


def test_the_analytic_shoulder_is_the_apps():
    c = torch.tensor([0.0, 0.3, 165 / 255, 0.9, 1.0]).view(1, 1, 5, 1).repeat(1, 3, 1, 1)
    y = analytic_shoulder(c)[0, 1, :, 0] / 203.0                          # grey: BT.2020 of a grey is the same grey
    want = torch.tensor([0.0, 0.3 ** 2.4, (165 / 255) ** 2.4, 0.9 ** 2.4 * 2 ** (2 * ((0.9 - 165 / 255) / (1 - 165 / 255)) ** 3), 4.0])
    assert torch.allclose(y, want, rtol=1e-3, atol=1e-6)
