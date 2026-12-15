"""tools/t3/shadow_diagnose.py: its variants change one thing each, and the summary keeps every failing clip."""
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(REPO / "tools" / "t3")]
import shadow_diagnose as sd  # noqa: E402


def test_each_variant_changes_one_thing_from_shipped():
    base_grade, base_flags = sd.VARIANTS["shipped"]
    assert base_flags == [] and base_grade == sd.BASE
    for v, (grade, flags) in sd.VARIANTS.items():
        if v == "shipped":
            continue
        changed = (grade != base_grade) + (len(flags) // 2)
        assert changed == 1, v


def row(clip, v, sh, verdict):
    return {"clip": clip, "look": "aces1", "variant": v, "p95": {b: (sh if b == "shadows" else 0.0) for b in sd.BANDS},
            "pixels": {b: 500 for b in sd.BANDS}, "verdict": {b: (verdict if b == "shadows" else "PASS") for b in sd.BANDS}}


def test_summary_lists_every_shipped_shadow_fail_and_ignores_unmeasured():
    rows = [row("a", "shipped", 0.4, "FAIL"), row("a", "no_clean", 0.05, "PASS"),
            row("b", "shipped", 0.9, "NOT_MEASURED"), row("c", "shipped", 0.02, "PASS")]
    s = sd.summarise(rows)
    assert [t["clip"] for t in s["tail"]] == ["a"] and s["tail"][0]["no_clean"] == 0.05
    sh = s["variants"]["shipped"]["shadows"]
    assert sh["measured"] == 2 and sh["fail"] == 1
