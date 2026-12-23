"""Exercise the release policy and the real model entry points."""

import datetime
import subprocess
import sys
import unittest

from tools.audit_release import EXPIRES, collect, eligible


class TestPillowIsolation(unittest.TestCase):
    def test_release_policy(self):
        dep = dict(name="pillow", version="13.0.0")
        finding = dict(id="CVE-2026-137940", fix_versions=[])
        day = datetime.date(2026, 12, 23)
        self.assertTrue(eligible(dep, finding, day))
        self.assertFalse(eligible(dep, finding, EXPIRES))
        self.assertFalse(eligible(dep, dict(finding, fix_versions=["13.0.1"]), day))
        self.assertFalse(eligible(dep, dict(finding, id="unrelated"), day))
        self.assertFalse(eligible(dict(dep, version="12.3.0"), finding, day))
        self.assertFalse(eligible(dict(dep, name="another"), finding, day))

    def test_editable_checkout(self):
        project = dict(name="rudra-hdr", skip_reason="editable package")
        dependency = dict(name="pillow", vulns=[dict(id="another")])
        report = dict(dependencies=[project, dependency])
        self.assertEqual(collect(report, True), [(dependency, {"id": "another"})])
        with self.assertRaises(ValueError):
            collect(report, False)
        project["name"] = "other"
        with self.assertRaises(ValueError):
            collect(report, True)

    def test_commands(self):
        for command in ("setup", "prompts", "run"):
            with self.subTest(command=command):
                subprocess.run([sys.executable, "-c", """
import importlib
import io
import runpy
import sys
command = sys.argv[1]
sys.argv = [command, "--help"]
try:
    runpy.run_module("rudra.genfill." + command, run_name="__main__")
except SystemExit as exc:
    assert exc.code == 0
else:
    raise AssertionError("missing command entry point")
from PIL import Image
for name in ("PIL.ImageMath", "PIL._imagingmath"):
    assert name in sys.modules and sys.modules[name] is None
    try:
        importlib.import_module(name)
    except ModuleNotFoundError:
        continue
    raise AssertionError(name)
for fmt in ("PNG", "JPEG", "TIFF"):
    buf = io.BytesIO()
    Image.new("RGB", (16, 16), "white").save(buf, fmt)
    with Image.open(buf) as image:
        assert image.convert("RGB").getpixel((0, 0)) == (255, 255, 255)
""", command], stdout=subprocess.DEVNULL, check=True, timeout=120)
