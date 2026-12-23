"""Run pip-audit with a temporary, visible Pillow release decision."""

import datetime as dt
import json
import subprocess
import sys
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


def collect(report, skip_editable):
    findings = []
    for dep in report["dependencies"]:
        if "skip_reason" in dep:
            print(dep["name"], dep["skip_reason"])
            if skip_editable and dep["name"] == "rudra-hdr" and "editable" in dep["skip_reason"].lower():
                continue
            raise ValueError("Unexpected skipped dependency")
        findings.extend((dep, vuln) for vuln in dep["vulns"])
    return findings


def main():
    result = subprocess.run(
        ["pip-audit", "--format=json", "--progress-spinner=off", *sys.argv[1:]],
        stdout=subprocess.PIPE, text=True, check=False,
    )
    if result.returncode not in (0, 1):
        return 1
    report = json.loads(result.stdout)
    findings = collect(report, "--skip-editable" in sys.argv)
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
    sys.exit(main())
