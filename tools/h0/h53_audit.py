"""Audit H53 against shipped, H50 shot and H52 adaptive in each look separately."""
import json
from pathlib import Path
import sys

from tools.h0 import h51_audit, h53_quiet as model

PANELS = {"h18": "h52_adaptive/h18", "h49": "h52_adaptive/h49", "h50": "h52_adaptive/h50",
          "h51": "h52_adaptive/h51", "h52": "h52_adaptive/fresh", "fresh": "fresh"}
STUDIO = "h52/13_aces2"


def audit(folder):
    result = h51_audit.audit(folder, experiment=model, panels=PANELS)
    base = h51_audit.report.BASE
    result["support"], result["versus_h52"] = {}, {}
    for name, panel in PANELS.items():
        rows = list(map(json.loads, (folder / name / "rows.jsonl").read_bytes().splitlines()))
        if panel.startswith("h52_adaptive/"):
            old = list(map(json.loads, (base / panel / "rows.jsonl").read_bytes().splitlines()))
            for r, o in zip(rows, old, strict=True):
                if r.get("adaptive") != o.get("adaptive"):
                    raise ValueError("H52 control drift " + name + "/" + r["clip"])
        summary = json.loads((folder / name / "result.json").read_bytes())
        for look, group in summary["looks"].items():
            checks = group["checks"]["quiet"]
            errors = group["errors"]
            key = name + "/" + look
            result["support"][key] = dict(
                eligible=group["eligible"], clipped=group["measured"], motion=group["motion"],
                motion_fail=[c for c, v in checks["checks"].items() if "motion" in v["failed"]],
                failed=checks["failed"], missing=checks["missing"], errors=errors)
            result["versus_h52"][key] = {
                kind: errors["quiet"][kind]["mae"] <= errors["adaptive"][kind]["mae"]
                if errors["quiet"][kind]["pairs"] else None for kind in ("moving", "stable")}
    for key in ("h18/19_aces1", "h18/19_aces2", STUDIO):
        if key not in result["views"]:
            raise ValueError("Missing required view " + key)
    studio = result["views"][STUDIO]["arms"]
    result["studio_kontrast"] = dict(limit=result["views"][STUDIO]["relative_limit"],
                                     **{k: studio[k]["p95"] for k in ("shipped", "adaptive", "quiet")})
    return result


if __name__ == "__main__":
    root = Path(sys.argv[1])
    h51_audit.report.a.screen.dump(root / "audit.json", audit(root))
