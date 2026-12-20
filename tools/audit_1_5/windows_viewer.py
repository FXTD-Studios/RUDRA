"""Check a built Windows viewer and its matching Qt test binary on the 96-frame review plate."""
import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
from pathlib import Path
import subprocess
import time
import xml.etree.ElementTree as ET

PLATE = "aa5cff9fe69f9d3f7d48ef0d329341971fca0f3a9e0ee565e9b85fbe638444c1"
FIT = "FTriggersFitButStillTypesInTextFields"


def verify_plate(path):
    if hashlib.sha256(path.read_bytes()).hexdigest() != PLATE:
        raise ValueError("Unexpected RUDRA-QA-96.mp4. Existing file preserved.")


def verify_fit(xml):
    cases = list(ET.parse(xml).iter("testcase"))
    if any(c.find("failure") is not None or c.find("error") is not None for c in cases):
        raise RuntimeError("Viewer tests failed")
    if not any(c.get("classname") == "AppActions" and c.get("name") == FIT
               and c.get("status") == "run" and c.get("result") == "completed"
               and c.find("skipped") is None for c in cases):
        raise RuntimeError("Fit did not run")


def visible(pid):
    user = ctypes.WinDLL("user32")
    found = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        window = wintypes.HWND(hwnd)
        user.GetWindowThreadProcessId(window, ctypes.byref(owner))
        if owner.value == pid and user.IsWindowVisible(window) and not user.IsIconic(window):
            found.append(hwnd)
        return True

    user.EnumWindows(visit, 0)
    return bool(found)


def require_window(process):
    if process.poll() is not None or not visible(process.pid):
        raise RuntimeError("The desktop exited or lost its window during validation")


def verify_report(report):
    if (report.get("verdict") != "GRABBED" or report.get("frame_count") != 96
            or report.get("frame_shown") != 48 or not report.get("fullscreen_roundtrip")
            or report.get("played", 0) < 12 or report.get("skipped") != 0):
        raise RuntimeError("Incomplete playback or wrong frame")
    for mode in ("sdr", "sdr_graded", "model"):
        view = report[mode]
        if not (view["grabbed"] and view["saved"] and Path(view["file"]).stat().st_size
                and view["p99_code"] > view["p50_code"]):
            raise RuntimeError(f"Missing or blank diagnostic picture in {mode}")


def check(app, tests, plate, out):
    verify_plate(plate)
    out.mkdir(parents=True, exist_ok=False)
    report = out / "viewer.json"
    xml = out / "fit.xml"
    with (out / "viewer.log").open("w") as log:
        p = subprocess.Popen([app, "--view-check", report, "--movie", plate, "--out", out,
                              "--frame", "48", "--playback-check"], cwd=app.parent,
                             stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 30
            while p.poll() is None and not visible(p.pid) and time.monotonic() < deadline:
                time.sleep(.1)
            require_window(p)
            subprocess.run([tests, "--gtest_filter=AppActions." + FIT, "--gtest_output=xml:" + str(xml)],
                           check=True, cwd=tests.parent, timeout=60, stdout=log, stderr=subprocess.STDOUT)
            verify_fit(xml)
            require_window(p)
            # The diagnostic exits normally only after capturing all three live swapchain views.
            if p.wait(timeout=180) != 0:
                raise RuntimeError(f"Viewer diagnostic failed, see {out}")
            verify_report(json.loads(report.read_bytes()))
        finally:
            if p.poll() is None:
                p.kill()
                p.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("app", "tests", "plate", "out"):
        parser.add_argument(arg, type=lambda value: Path(value).resolve())
    check(**vars(parser.parse_args()))
    print("Viewer, Fit, playback, seek and full screen passed")
