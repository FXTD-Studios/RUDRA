"""tools/emit_qa_golden.py: the M2 goldens are deterministic, canonical, and still match the meter that made them."""
import json
import sys
from pathlib import Path

import numpy as np
import pytest

REPO = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(REPO), str(REPO / "tools")]
import emit_qa_golden as eg  # noqa: E402

GOLDEN = REPO / "native" / "tests" / "golden" / "qa_meter"


def test_every_case_runs_and_its_report_is_canonical():
    for k, (name, make) in enumerate(eg.CASES.items()):
        text = eg.canonical(eg.run_case(make(np.random.default_rng(1 + k))))
        r = json.loads(text)
        assert r["tool"]["name"] == "canonical" and r["tool"]["rudra_version"] is None, name
        assert r["schema"] == "rudra.hdr_qa" and text.endswith("\n"), name


def test_emitting_twice_gives_the_same_bytes():
    make = eg.CASES["still_bands"]
    a = eg.canonical(eg.run_case(make(np.random.default_rng(7))))
    b = eg.canonical(eg.run_case(make(np.random.default_rng(7))))
    assert a == b


def test_the_cases_reach_every_part_the_port_needs():
    still = json.loads(eg.canonical(eg.run_case(eg.CASES["still_bands"](np.random.default_rng(1)))))
    assert "still_pixel_flicker" in json.dumps(still)
    inv = json.loads(eg.canonical(eg.run_case(eg.CASES["invalid_gamut"](np.random.default_rng(2)))))
    nan_check = [c for c in inv["checks"] if c["id"] == "invalid.nan"][0]
    assert nan_check["verdict"] == "FAIL"


def _in_reference_environment(env: dict) -> bool:
    import platform

    import cv2
    return (env["python"], env["numpy"], env["opencv"], env["system"], env["machine"]) == (
        platform.python_version(), np.__version__, cv2.__version__, platform.system(), platform.machine())


def _agree(golden, got, path=""):
    """Every key, list length, string, bool, int and null equal; every float within 1e-6 + 2e-5 * |golden|."""
    if isinstance(golden, dict):
        assert isinstance(got, dict) and set(golden) == set(got), path
        for k in golden:
            _agree(golden[k], got[k], f"{path}.{k}")
    elif isinstance(golden, list):
        assert isinstance(got, list) and len(golden) == len(got), path
        for i, (a, b) in enumerate(zip(golden, got)):
            _agree(a, b, f"{path}[{i}]")
    elif isinstance(golden, float) and isinstance(got, float):
        assert abs(golden - got) <= 1e-6 + 2e-5 * abs(golden), (path, golden, got)
    else:
        assert type(golden) is type(got) and golden == got, (path, golden, got)


@pytest.mark.skipif(not (GOLDEN / "manifest.json").exists(), reason="goldens not emitted yet")
def test_committed_goldens_still_match_the_python_meter():
    """Byte for byte in the environment the manifest names (the emitter's documented reference .venv). Elsewhere,
    NumPy's float32 reductions differ in their last bits between versions and machines (RC1 audit, 19 Dec 2026:
    exposure_change moved by up to 5e-7 stop with NumPy 2.5.5 and 2.2.6 on Linux), so the Python report must agree
    in every verdict, count, key and string and in every number to 1e-6 + 2e-5 * |x|. The C++ meter is still held to
    the committed bytes on every OS (QaReport.CanonicalBytesAndReadableReport)."""
    import cv2
    m = json.loads((GOLDEN / "manifest.json").read_text(encoding="utf-8"))
    if _in_reference_environment(m["environment"]):
        assert eg.main(["--out", str(GOLDEN), "--check", "--seed", str(m["seed"])]
                       + ([] if m["environment"]["opencv_optimized"] else ["--no-cv-optimized"])) == 0
        return
    was = cv2.useOptimized()
    try:
        cv2.setUseOptimized(m["environment"]["opencv_optimized"])
        for k, (name, make) in enumerate(eg.CASES.items()):
            got = json.loads(eg.canonical(eg.run_case(make(np.random.default_rng(m["seed"] + k)))))
            golden = json.loads((GOLDEN / name / "golden.json").read_text(encoding="utf-8"))
            _agree(golden, got, name)
    finally:
        cv2.setUseOptimized(was)


def test_opencvs_code_path_no_longer_changes_any_report():
    """Pinned 15 Dec 2026 (docs/roadmap/RUDRA_M2_QA_PORT_PLAN.md): the structure blur runs on OpenCV's plain path, so
    a report is the same bytes whether OpenCV's optimized paths are on or off."""
    import cv2
    was = cv2.useOptimized()
    try:
        out = {}
        for flag in (True, False):
            cv2.setUseOptimized(flag)
            out[flag] = [eg.canonical(eg.run_case(make(np.random.default_rng(1 + k))))
                         for k, (name, make) in enumerate(eg.CASES.items()) if name in ("still_bands", "wide_resize")]
        assert out[True] == out[False]
    finally:
        cv2.setUseOptimized(was)
