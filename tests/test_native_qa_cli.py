"""M2.5. Set RUDRA_NATIVE_QA to a built rudra-native with OpenCV on PATH."""
import json
import os
from pathlib import Path
import runpy
import subprocess

import cv2
import numpy as np
import pytest
from qa_agree import EXACT, agree

from rudra.delivery.exr import write_exr
from rudra.qa.hdr_qa import main

EXE = os.getenv("RUDRA_NATIVE_QA")
pytestmark = pytest.mark.skipif(not EXE, reason="set RUDRA_NATIVE_QA to the native executable")
ENC = ["--primaries", "rec2020", "--unit-nits", "1", "--referred", "display"]
XY = (.708, .292, .170, .797, .131, .046, .3127, .3290)
GOLD = Path(__file__).resolve().parents[1] / "native/tests/golden/qa_meter/cuts_given"
errors = runpy.run_path(str(Path(__file__).with_name("test_qa_schema.py")))["errors"]


def invoke(args, status):
    p = subprocess.run([EXE, "qa", *map(str, args)], capture_output=True, text=True, timeout=30)
    assert p.returncode == status, (p.returncode, p.stdout, p.stderr)
    return p.stdout


@pytest.fixture
def seq(tmp_path):
    render, source = tmp_path / "render exr", tmp_path / "source"
    render.mkdir()
    source.mkdir()
    for i in range(6):
        rgb = np.load(GOLD / f"f{i:03}.rgb.npy")
        codes = np.load(GOLD / f"f{i:03}.codes.npy")
        write_exr(render / f"shot.{1001+i}.exr", rgb, half=False, chromaticities=XY)
        assert cv2.imwrite(str(source / f"plate.{1001+i}.png"), codes[:, :, ::-1])
    return render, source


@pytest.mark.parametrize("case", ["paired", "subset", "fractional", "invalid", "gap"])
def test_native_report_matches_python(seq, tmp_path, case):
    render, source = seq
    args = [str(render), *ENC, "--peak-nits", "1000"]
    if case in ("paired", "subset", "fractional"):
        args += ["--source-dir", str(source), "--source-transfer", "gamma24",
                 "--source-primaries", "rec709", "--cuts", "3" if case == "paired" else "2"]
    if case in ("subset", "fractional"):
        level = "996.125" if case == "fractional" else "996"
        args += ["--first", "1", "--count", "4", "--declared-maxcll", level, "--declared-maxfall", "84"]
    if case == "invalid":
        rgb = np.load(GOLD / "f000.rgb.npy")
        rgb[:5] = -10
        write_exr(render / "shot.1001.exr", rgb, half=False, reconstruction_mask=np.ones(rgb.shape[:2], np.float32))
    if case == "gap":
        (render / "shot.1003.exr").unlink()
    ref, out = tmp_path / "reference", tmp_path / "native"
    status = main([*args, "--out", str(ref)])
    assert status == int(case in ("invalid", "gap"))
    stdout = invoke([*args, "--out", out], status)
    raw = (out / "qa_report.json").read_bytes()
    actual = json.loads(raw)
    expected = json.loads((ref / "qa_report.json").read_bytes())
    assert not errors(actual)
    assert actual["verdict"] in stdout and "**" + actual["verdict"] + "**" in (out / "qa_report.md").read_text("utf8")
    assert actual["tool"]["name"] == "rudra-native"
    for key in ("name", "rudra_version"):
        old = json.dumps(actual["tool"][key]).encode()
        raw = raw.replace(old, json.dumps(expected["tool"][key]).encode(), 1)
    want = (ref / "qa_report.json").read_bytes().replace(b"\r\n", b"\n")
    if raw != want:
        # Across machines the two meters' float32 work can land a few last bits apart (tests/qa_agree.py); the same
        # bytes are still asked for with RUDRA_QA_GOLDEN_EXACT=1.
        assert not EXACT, "the native report's bytes differ from the Python report's"
        agree(json.loads(want), json.loads(raw), case)


@pytest.mark.parametrize("file", ["qa_report.json", "qa_report.md"])
def test_exclusive(seq, file):
    render, _ = seq
    before = set(render.iterdir())
    existing = render / file
    existing.write_bytes(b"retain this")
    invoke([render, *ENC], 2)
    assert existing.read_bytes() == b"retain this"
    assert set(render.iterdir()) == before | {existing}


def test_refuse_bad_inputs(seq):
    render, source = seq
    invoke([render], 64)
    invoke([render, *ENC, "--count", "0"], 64)
    invoke([render, *ENC, "--declared-maxcll", "nan"], 64)
    invoke([render, *ENC, "--source-transfer", "gamma24"], 64)
    invoke([render, *ENC, "--cuts", "6"], 64)
    invoke([render, "--primaries", "rec709", *ENC[2:]], 2)
    args = [render, *ENC, "--source-dir", source]
    png = source / "plate.1002.png"
    png.rename(source / "plate.1010.png")
    invoke(args, 2)
    (source / "plate.1010.png").unlink()
    invoke(args, 2)
    assert cv2.imwrite(str(png), np.zeros((10, 20, 3), np.uint8))
    invoke(args, 2)
    assert not list(render.glob("qa_report.*"))
