"""Audit H52 and report the matched changes in each look separately."""
import json
from pathlib import Path
import sys

from tools.h0 import h51_audit, h52_adaptive as model

PANELS = {**h51_audit.PANELS, "h51": "h51_motion/fresh"}


def audit(folder):
    result = h51_audit.audit(folder, experiment=model, panels=PANELS)
    result["support"] = {}
    for name in PANELS:
        summary = json.loads((folder / name / "result.json").read_bytes())
        for look, group in summary["looks"].items():
            checks = group["checks"]["adaptive"]
            motion_fail = [clip for clip, v in checks["checks"].items() if "motion" in v["failed"]]
            result["support"][name + "/" + look] = dict(
                eligible=group["eligible"], clipped=group["measured"], motion=group["motion"],
                motion_fail=motion_fail, failed=checks["failed"], missing=checks["missing"],
                errors=group["errors"])
    for key in ("h18/19_aces1", "h18/19_aces2"):
        if key not in result["views"]:
            raise ValueError("Missing Shanghai Bund")
    return result


if __name__ == "__main__":
    root = Path(sys.argv[1])
    h51_audit.report.a.screen.dump(root / "audit.json", audit(root))
