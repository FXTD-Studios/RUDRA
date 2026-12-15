"""Opt-in render reports. Set RUDRA_NATIVE_QA and put ffmpeg/ffprobe on PATH."""
import hashlib
import json
import os
from pathlib import Path
import runpy
import subprocess

import cv2
import numpy as np
import pytest

from rudra.delivery.exr import read_exr, write_exr

EXE = os.getenv("RUDRA_NATIVE_QA")
pytestmark = pytest.mark.skipif(not EXE, reason="set RUDRA_NATIVE_QA")
errors = runpy.run_path(str(Path(__file__).with_name("test_qa_schema.py")))["errors"]


def cli(*args, expected=0):
    p = subprocess.run([EXE, *map(str, args)], capture_output=True, text=True, timeout=60)
    assert p.returncode == expected, (p.returncode, p.stdout, p.stderr)
    return p.stdout


def check(file, stage, count):
    stem = file.parent / (file.stem + "_qa")
    report = json.loads(Path(str(stem) + ".json").read_bytes())
    md = Path(str(stem) + ".md").read_text("utf8")
    assert not errors(report)
    render = report["render"]
    assert Path(render["path"]) == file
    assert render["measurement_stage"] == stage
    assert render["frames"] == count
    assert render["sha256"] == hashlib.sha256(file.read_bytes()).hexdigest()
    assert render["sha256"] in md
    assert ("saved EXR" if stage == "saved_exr" else "before target encoding") in md
    return report


@pytest.fixture
def plate(tmp_path):
    path = tmp_path / "plate.png"
    assert cv2.imwrite(str(path), np.random.default_rng(8).integers(20, 190, (96, 128, 3), dtype=np.uint8))
    return path


@pytest.mark.parametrize("container,space", [("aces", "ap0"), ("acescg", "ap1"), ("linear", "rec2020"), ("rec709", "rec709")])
def test_master(tmp_path, plate, container, space):
    args = ["master", "analytic", plate, "--params", json.dumps({"container": container}), "--out"]
    base, saved = tmp_path / "base.exr", tmp_path / "take.001.exr"
    cli(*args, base)
    assert not list(tmp_path.glob("*_qa.*"))
    cli(*args, saved, "--qa-report", "on")
    report = check(saved, "saved_exr", 1)
    np.testing.assert_array_equal(read_exr(saved)[0], read_exr(base)[0])
    solo = tmp_path / "solo"
    solo.mkdir()
    (solo / saved.name).write_bytes(saved.read_bytes())
    cli("qa", solo, "--primaries", space, "--unit-nits", "203", "--referred", "scene")
    ref = json.loads((solo / "qa_report.json").read_bytes())
    assert report["render"]["encoding"] == ref["render"]["encoding"]
    for key in ("frames", "measured", "checks", "verdict", "complete"):
        assert report[key] == ref[key]


def decoded(movie):
    return subprocess.check_output(["ffmpeg", "-v", "error", "-i", str(movie), "-f", "rawvideo", "-"], timeout=30)


@pytest.mark.parametrize("target", ["hdr10", "hlg", "prores422hq", "ffv1rgb16"])
def test_movie(tmp_path, target):
    frames = tmp_path / "linear"
    frames.mkdir()
    for i, nits in enumerate((20, 100, 50)):
        np.save(frames / f"{i:03}.npy", np.full((96, 128, 3), nits, dtype=np.float32))
    args = ["deliver", frames, "--source-space", "rec2020", "--nits-scale", "1", "--target", target, "--output"]
    base = json.loads(cli(*args, tmp_path / "base"))
    assert not list(tmp_path.glob("*_qa.*"))
    saved = json.loads(cli(*args, tmp_path / "result", "--qa-report", "on"))
    report = check(Path(saved["file"]), "linear_pre_encode", 3)
    for key in ("maxcll", "maxfall"):
        assert report["measured"]["luminance"][key] == saved[key] == 100
    pixels = decoded(saved["file"])
    assert pixels and pixels == decoded(base["file"])


@pytest.mark.parametrize("suffix", ["json", "md"])
def test_collision(tmp_path, plate, suffix):
    existing = tmp_path / ("keep_qa." + suffix)
    existing.write_bytes(b"original")
    frame = tmp_path / "frame.npy"
    np.save(frame, np.full((96, 128, 3), 0.5, dtype=np.float32))
    cli("master", "analytic", plate, "--out", tmp_path / "keep.exr", "--qa-report", "on", expected=2)
    cli("deliver", tmp_path, "--output", tmp_path / "keep", "--qa-report", "on", expected=2)
    assert existing.read_bytes() == b"original"
    assert set(tmp_path.iterdir()) == {existing, plate, frame}


def test_failure(tmp_path, plate):
    out = tmp_path / "fail.exr"
    cli("master", "analytic", plate, "--out", out, "--qa-report", "bad", expected=64)
    cli("master", "analytic", tmp_path / "missing.png", "--out", out, "--qa-report", "on", expected=2)
    bad = tmp_path / "bad.npy"
    bad.write_bytes(b"broken")
    cli("deliver", bad, "--output", out, "--qa-report", "on", expected=2)
    assert not list(tmp_path.glob("*_qa.*"))


@pytest.mark.parametrize("ext", ["npy", "exr"])
def test_strict_declarations(tmp_path, ext):
    src = tmp_path / ("source." + ext)
    grey = np.full((96, 128, 3), .25, np.float32)
    if ext == "exr":
        write_exr(src, grey)
    else:
        np.save(src, grey)
    opts = ["deliver", src, "--target", "ffv1rgb16", "--output"]
    args = [*opts, tmp_path / "checked", "--strict-colour"]
    space, scale = ["--source-space", "rec709"], ["--nits-scale", "203"]
    for extra in ([], space, scale, space + scale + scale, space + scale + space,
                  space + ["--nits-scale", "nan"], space + ["--nits-scale", "0"]):
        cli(*args, *extra, expected=64)
    assert not list(tmp_path.glob("checked*"))
    a = json.loads(cli(*opts, tmp_path / "base"))
    b = json.loads(cli(*args, *space, *scale))
    assert "input_colour" not in a
    assert b["input_colour"] == dict(primaries="rec709", nits_scale=203, how_known="user", strict=True)
    assert decoded(a["file"]) == decoded(b["file"])


def test_strict_refuses_late_conflict(tmp_path):
    grey = np.full((96, 128, 3), .25, np.float32)
    write_exr(tmp_path / "a.exr", grey)
    write_exr(tmp_path / "b.EXR", grey, chromaticities=(.708, .292, .170, .797, .131, .046, .3127, .3290))
    cli("deliver", tmp_path, "--source-space", "rec709", "--nits-scale", "203", "--output",
        tmp_path / "result", "--strict-colour", "--qa-report", "on", expected=2)
    assert not list(tmp_path.glob("result*"))
