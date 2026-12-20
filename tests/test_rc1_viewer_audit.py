from pathlib import Path
import subprocess
import sys
from unittest.mock import Mock, patch

import pytest

from tools.audit_1_5 import windows_viewer as viewer


def test_fit_must_execute(tmp_path):
    xml = tmp_path / "fit.xml"
    for status, result, body in [
        ("notrun", "suppressed", ""), ("run", "skipped", "<skipped/>"),
        ("run", "completed", "<failure/>"), ("run", "completed", "<error/>"),
        ("run", "completed", "<skipped/>"),
    ]:
        xml.write_text(f'<testcase classname="AppActions" name="{viewer.FIT}" status="{status}" '
                       f'result="{result}">{body}</testcase>')
        with pytest.raises(RuntimeError):
            viewer.verify_fit(xml)
    xml.write_text("<testsuites/>")
    with pytest.raises(RuntimeError):
        viewer.verify_fit(xml)
    xml.write_text(f'<testcase classname="AppActions" name="{viewer.FIT}" status="run" result="completed"/>')
    viewer.verify_fit(xml)


def test_closed_or_hidden_window_fails():
    proc = Mock()
    for code, visible in [(0, True), (1, True), (None, False)]:
        proc.poll.return_value = code
        with patch.object(viewer, "visible", return_value=visible), pytest.raises(RuntimeError):
            viewer.require_window(proc)


def test_substitute_preserved_and_stale_evidence_refused(tmp_path):
    clip = tmp_path / "RUDRA-QA-96.mp4"
    clip.write_bytes(b"other")
    with pytest.raises(ValueError):
        viewer.verify_plate(clip)
    assert clip.read_bytes() == b"other"
    with patch.object(viewer, "verify_plate"), pytest.raises(FileExistsError):
        viewer.check(None, None, clip, tmp_path)
    with pytest.raises(RuntimeError):
        viewer.verify_report({"verdict": "GRABBED", "frame_shown": 47})


def test_substituted_plate_fails_at_the_command_line(tmp_path):
    clip = tmp_path / "RUDRA-QA-96.mp4"
    clip.write_bytes(b"substitute")
    result = subprocess.run([sys.executable, str(Path(viewer.__file__)), "app", "tests",
                             str(clip), str(tmp_path / "out")], capture_output=True, timeout=10)
    assert result.returncode != 0 and b"Unexpected RUDRA-QA-96.mp4" in result.stderr
    assert clip.read_bytes() == b"substitute"
    assert not (tmp_path / "out").exists()


@pytest.mark.parametrize("skip", [False, True])
def test_launcher_rejects_window_loss_or_skipped_fit(tmp_path, skip):
    def write_xml(*args, **kwargs):
        result = "skipped" if skip else "completed"
        (out / "fit.xml").write_text(
            f'<testcase classname="AppActions" name="{viewer.FIT}" status="run" result="{result}"/>')

    out = tmp_path / "out"
    app = Mock(pid=42)
    app.poll.return_value = None
    with patch.object(viewer, "verify_plate"), patch.object(viewer.subprocess, "Popen", return_value=app), \
            patch.object(viewer.subprocess, "run", side_effect=write_xml), \
            patch.object(viewer, "visible", side_effect=[True, True, False]):
        with pytest.raises(RuntimeError, match="Fit did not run" if skip else "lost its window"):
            viewer.check(tmp_path / "app", tmp_path / "tests", tmp_path / "plate", out)
    app.kill.assert_called_once()
    app.wait.assert_called_once()
