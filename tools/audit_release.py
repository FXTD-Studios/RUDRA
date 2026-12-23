"""Run pip-audit with a temporary, visible Pillow release decision."""

import datetime as dt
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path
import urllib.request

EXPIRES = dt.date(2027, 1, 7)
IDS = {"CVE-2026-137940", "GHSA-rr9w-vmjp-9cg9"}


def eligible(dep, finding, today):
    return (
        today < EXPIRES
        and dep["name"].lower() == "pillow"
        and dep["version"] == "13.0.0"
        and finding["fix_versions"] == []
        and bool(IDS.intersection([finding["id"], *finding.get("aliases", [])]))
    )


def pins(packages):
    # The CI runner installs the official CPU wheel. PyPI advisories are
    # indexed by upstream version, without PyTorch's local build suffix.
    for package in packages:
        name, version = package["name"], package["version"]
        if name == "rudra-hdr" and package.get("editable_project_location"):
            continue
        if name == "torch" and re.fullmatch(r"\d+\.\d+\.\d+\+cpu", version):
            print(f"Checking {name} {version} against upstream advisories")
            version = version.removesuffix("+cpu")
        yield f"{name}=={version}"


def main(directory):
    args = sys.argv[1:]
    if args == ["--local"]:
        packages = json.loads(subprocess.check_output(
            [sys.executable, "-m", "pip", "list", "--local", "--format=json"]
        ))
        requirements = "\n".join(pins(packages)) + "\n"
        path = Path(directory) / "installed.txt"
        path.write_text(requirements, encoding="utf-8")
        args = ["-r", str(path), "--no-deps", "--disable-pip"]
    result = subprocess.run(
        ["pip-audit", "--format=json", "--progress-spinner=off", *args],
        stdout=subprocess.PIPE, text=True, check=False,
    )
    if result.returncode not in (0, 1):
        return 1
    report = json.loads(result.stdout)
    findings = []
    for dep in report["dependencies"]:
        if "skip_reason" in dep:
            print(dep["name"], dep["skip_reason"])
            return 1
        findings.extend((dep, vuln) for vuln in dep["vulns"])
    if not findings:
        return result.returncode
    today = dt.datetime.now(dt.timezone.utc).date()
    for dep, vuln in findings:
        print(dep["name"], dep["version"], vuln["id"], vuln["fix_versions"])
    if not all(eligible(d, v, today) for d, v in findings):
        return 1
    # A new upstream release triggers review even if the advisory feed lags.
    with urllib.request.urlopen("https://pypi.org/pypi/pillow/json", timeout=20) as response:
        if json.load(response)["info"]["version"] != "13.0.0":
            print("Review the new Pillow release and remove the temporary exception.")
            return 1
    print(f"::warning::Pillow 13.0.0 remains affected by CVE-2026-137940. "
          f"ImageMath blocked in model CLI processes only. Exception expires {EXPIRES} UTC.")
    return 0


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        sys.exit(main(directory))
