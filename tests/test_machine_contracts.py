"""W2. Exercise versioned documents at the producer boundary, including invalid variants."""
import copy
import json
import os
from pathlib import Path
import shutil
import subprocess

import cv2
import numpy as np
import pytest

from rudra.qa.input_analysis import main as analyze

ROOT = Path(__file__).resolve().parents[1]
QUEUE = ROOT / "native/tests/golden/queue"
CLI = os.getenv("RUDRA_NATIVE_QA")


def validate(name, doc, *mutations):
    path = ROOT / "docs/schemas" / f"rudra.{name}.v1.schema.json"
    cases = [doc]
    for keys, value in mutations:
        changed = copy.deepcopy(doc)
        parent = changed
        for key in keys[:-1]:
            parent = parent[key]
        if value is ...:
            del parent[keys[-1]]
        else:
            parent[keys[-1]] = value
        cases.append(changed)
    try:
        from jsonschema import Draft202012Validator
    except ImportError:
        # A Windows development installation may only have PowerShell's bundled validator.
        if not shutil.which("pwsh"):
            pytest.fail("Install the test dependencies to validate JSON Schema")
        script = r"""
$ErrorActionPreference = 'Stop'
$items = [Console]::In.ReadToEnd() | ConvertFrom-Json -Depth 100 -NoEnumerate -DateKind String
foreach ($item in $items) {
    $json = ConvertTo-Json -InputObject $item -Compress -Depth 100
    Test-Json -Json $json -SchemaFile $env:RUDRA_SCHEMA -ErrorAction SilentlyContinue
}
"""
        result = subprocess.run(["pwsh", "-NoProfile", "-NonInteractive", "-Command", script],
                                input=json.dumps(cases), capture_output=True, text=True, timeout=45,
                                env={**os.environ, "RUDRA_SCHEMA": str(path)})
        assert not result.stderr, result.stderr
        assert result.stdout.splitlines() == ["True"] + ["False"] * len(mutations)
    else:
        schema = json.loads(path.read_bytes())
        Draft202012Validator.check_schema(schema)
        checker = Draft202012Validator(schema)
        checker.validate(doc)
        for invalid, (keys, _) in zip(cases[1:], mutations):
            assert not checker.is_valid(invalid), keys


def test_queue_contract():
    job = json.loads((QUEUE / "project/queue.json").read_bytes())
    validate("queue", job, (["jobs"], []), (["defaults", "checkpoint"], ...),
             (["jobs", 0, "input"], ""), (["jobs", 1, "options", "crf"], "high"),
             (["defaults", "output"], "oops"))
    for item in job["jobs"]:
        item.setdefault("options", {})["checkpoint"] = "analytic.json"
    del job["defaults"]
    validate("queue", job, (["jobs", 0, "options", "checkpoint"], ...))


@pytest.mark.parametrize("file", ["state_first.json", "state_final.json"])
def test_queue_state_contract(file):
    validate("queue_state", json.loads((QUEUE / file).read_bytes()), (["queue_sha256"], "invalid"),
             (["jobs", 0, "artifacts"], ...), (["jobs", 0, "identity", "source"], "unknown"),
             (["jobs", 0, "progress", "phase"], "starting"), (["jobs", 0, "status"], "finished"))


def test_analysis_contract(tmp_path):
    assert cv2.imwrite(str(tmp_path / "plate.png"), np.full((96, 128, 3), 80, np.uint8))
    assert analyze([str(tmp_path)]) == 0
    validate("input_analysis", json.loads((tmp_path / "input_analysis.json").read_bytes()),
             (["source", "colour", "primaries", "how_known"], ...), (["measured", "cuts", "frames"], [0, -1]),
             (["source", "colour", "range", "how_known"], "guessed"))


@pytest.mark.skipif(not CLI, reason="set RUDRA_NATIVE_QA for live producer tests")
def test_provenance_contracts(tmp_path):
    plate, movie = tmp_path / "plate.png", tmp_path / "plate.mp4"
    assert cv2.imwrite(str(plate), np.full((96, 128, 3), 80, np.uint8))
    subprocess.run([CLI, "master", "analytic", str(plate), "--out", str(tmp_path / "still.exr")],
                   check=True, timeout=60)
    validate("master_provenance", json.loads((tmp_path / "still.json").read_bytes()),
             (["transfer"], "pq"), (["diffuse_white_nits"], 0), (["resolution"], [128]))
    subprocess.run(["ffmpeg", "-v", "error", "-loop", "1", "-i", str(plate), "-frames:v", "4",
                    "-vf", "format=yuv420p,setparams=color_primaries=bt709:color_trc=bt709:colorspace=bt709:range=tv",
                    "-c:v", "libx264", "-color_range", "tv", "-color_primaries", "bt709",
                    "-color_trc", "bt709", "-colorspace", "bt709", str(movie)], check=True, timeout=30)
    grade = tmp_path / "grade.json"
    grade.write_text('{"analytic": true}', encoding="utf8")
    subprocess.run([CLI, "video", "-", str(movie), "--output", str(tmp_path / "export.mp4"),
                    "--grade", str(grade), "--audio", "none", "--preset", "ultrafast", "--dynamic-metadata", "off"],
                   check=True, timeout=60)
    video = json.loads((tmp_path / "export.mp4.json").read_bytes())
    assert "hevc_quality" not in video
    validate("video_provenance", video,
             (["encoder_input_precision_bits"], 8), (["input_contract", "transfer"], ...),
             (["frames", 0, "index"], -1))
    validate("video_provenance", video | {"hevc_quality": "qp1"},
             (["hevc_quality"], "qp4"), (["delivery_format"], "ffv1rgb16"))
