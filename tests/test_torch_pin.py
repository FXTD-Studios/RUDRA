"""RC1 audit (19 Dec 2026): torch 2.16.0 (17 Dec 2026) removed torch.jit.script, trace and load. The native package
contract is a TorchScript model.ts (tools/export_model.py, Gate A), so the export failed on every runner that took the
newest torch. pyproject.toml and every workflow install pin the same bound; this test keeps them together and says
plainly when the installed torch cannot export. The AI fill bootstrap installs the same bound on users' machines:
2.16 is untested there."""
import re
from pathlib import Path

import torch

REPO = Path(__file__).resolve().parents[1]
BOUND = "<2.16"


def test_installed_torch_can_write_torchscript():
    missing = [n for n in ("script", "trace", "load", "save") if not hasattr(torch.jit, n)]
    assert not missing, (f"torch {torch.__version__} has no torch.jit.{', '.join(missing)}: "
                         f"tools/export_model.py cannot write model.ts (pin torch{BOUND})")


def test_pyproject_and_workflows_pin_the_same_bound():
    pyproject = (REPO / "pyproject.toml").read_text(encoding="utf-8")
    assert re.search(r'"torch>=[\d.]+,' + re.escape(BOUND) + '"', pyproject)
    unpinned = []
    scripts = [REPO / "scripts" / n for n in ("native_gate_a.sh", "genfill_bootstrap.sh", "genfill_bootstrap.ps1", "genfill_setup.sh")]
    for wf in sorted((REPO / ".github" / "workflows").glob("*.yml")) + scripts:
        for n, line in enumerate(wf.read_text(encoding="utf-8").splitlines(), 1):
            if re.search(r"pip install\b", line) and re.search(r"(?<![\w-])torch(?![\w-])", line):
                if f'"torch{BOUND}"' not in line:
                    unpinned.append(f"{wf.relative_to(REPO)}:{n}: {line.strip()}")
    assert not unpinned, "torch installed without the export pin:\n" + "\n".join(unpinned)
