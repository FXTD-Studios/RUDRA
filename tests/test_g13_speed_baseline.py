"""tools/g13/speed_baseline.py: its plan, the ping-pong source and the first-versus-repeat summary."""
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(REPO / "tools" / "g13")]
import speed_baseline as sb  # noqa: E402


def test_plan_has_the_master_at_every_size_and_hdr10_at_hd():
    p = sb.plan()
    assert ("HD", "ffv1rgb16") in p and ("UHD", "ffv1rgb16") in p and ("DCI4K", "ffv1rgb16") in p
    assert ("HD", "hdr10") in p and len(p) == 4
    assert sb.SIZES["DCI4K"] == (4096, 2160)


def test_pingpong_goes_forward_then_back_without_repeating_the_ends():
    assert sb.pingpong(["a", "b", "c"], 7) == ["a", "b", "c", "b", "a", "b", "c"]
    assert sb.pingpong(["a"], 3) == ["a", "a", "a"]


def test_summary_keeps_the_first_run_apart_from_the_repeats():
    rows = [{"size": "HD", "format": "ffv1rgb16", "run": 1, "s_per_frame": 2.0, "peak_rss_gb": 1.2},
            {"size": "HD", "format": "ffv1rgb16", "run": 2, "s_per_frame": 1.5, "peak_rss_gb": 1.3},
            {"size": "HD", "format": "ffv1rgb16", "run": 3, "s_per_frame": 1.4, "peak_rss_gb": None}]
    s = sb.summarise(rows)["HD ffv1rgb16"]
    assert s["first_s_per_frame"] == 2.0 and s["repeat_median_s_per_frame"] == 1.5 and s["peak_rss_gb"] == 1.3
