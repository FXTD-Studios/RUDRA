import os
import sys

# Add project root to sys.path to ensure rudra package is importable during tests
sys.path.insert(0, os.path.abspath(os.path.dirname(__file__)))


import pytest  # noqa: E402
from pathlib import Path  # noqa: E402

ROOT = Path(__file__).resolve().parent


def pytest_addoption(parser):
    parser.addoption("--require-local-evidence", action="store_true",
                     help="fail, instead of skip, a local_evidence test whose files under reports/ are missing "
                          "(the release workstation run; CI has no reports/)")


def pytest_configure(config):
    config.addinivalue_line(
        "markers",
        "local_evidence(*paths): replays saved research evidence under reports/, which is not in git (.gitignore "
        "/reports/). Where a path is missing the test is skipped and says which; --require-local-evidence (or "
        "RUDRA_REQUIRE_LOCAL_EVIDENCE=1) makes that a failure. A skip is never a pass: -ra lists every one.")


def pytest_runtest_setup(item):
    for mark in item.iter_markers("local_evidence"):
        missing = [p for p in mark.args if not (ROOT / p).exists()]
        if not missing:
            continue
        message = "local evidence not in this checkout: " + ", ".join(missing)
        if item.config.getoption("--require-local-evidence") or os.environ.get("RUDRA_REQUIRE_LOCAL_EVIDENCE") == "1":
            pytest.fail(message, pytrace=False)
        pytest.skip(message)
