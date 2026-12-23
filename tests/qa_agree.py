"""How two HDR QA reports must agree when they come from different machines (RC1, 20 Dec 2026).

The goldens were written by the Python meter on one Windows machine. On GitHub's runners the same float32 work lands a
few last bits apart (the C++ meter under Windows, the Python meter under Linux), which shows in a report's sixth
significant digit, and now and then one borderline pixel falls on the other side of a threshold. So across machines a
report must keep every key, list length, string, bool and null, every verdict, and every integer that is not a pixel
count; every other number must agree to 1e-6 + 2e-5 * |x|, and pixel counts (keys naming "pixels") to 1 in 10,000 or
one pixel. Where the goldens were made, the bytes must still be identical: the callers check that first, and
RUDRA_QA_GOLDEN_EXACT=1 asks for identical bytes everywhere.
"""
import math
import os

EXACT = os.getenv("RUDRA_QA_GOLDEN_EXACT") == "1"


def _number(x) -> bool:
    return isinstance(x, (int, float)) and not isinstance(x, bool)


def agree(golden, got, path=""):
    """Raise AssertionError, naming the path, where `got` does not agree with `golden` as the module says."""
    if isinstance(golden, dict):
        assert isinstance(got, dict) and set(golden) == set(got), (path, sorted(set(golden) ^ set(got or {})))
        for k in golden:
            agree(golden[k], got[k], f"{path}.{k}")
    elif isinstance(golden, list):
        assert isinstance(got, list) and len(golden) == len(got), (path, len(golden), len(got or []))
        for i, (a, b) in enumerate(zip(golden, got)):
            agree(a, b, f"{path}[{i}]")
    elif _number(golden) and _number(got) and "pixels" in path.rsplit(".", 1)[-1]:
        assert abs(golden - got) <= max(1.0, 1e-4 * abs(golden)), (path, golden, got)
    elif isinstance(golden, float) and _number(got):
        assert math.isfinite(golden) == math.isfinite(got), (path, golden, got)
        assert abs(golden - got) <= 1e-6 + 2e-5 * abs(golden), (path, golden, got)
    else:
        assert type(golden) is type(got) and golden == got, (path, golden, got)
