"""Reproduce implicit grade divergence and check both explicit choices."""
import hashlib
import json
from pathlib import Path
import sys

from tools.h0.check_partial_colour import CLI, FIELDS, GRADE, export, fixture, pixels


def run(root):
    root.mkdir()
    src, tags = fixture(root, "transfer")
    base = json.loads(GRADE.read_bytes())
    if "lossy_source" in base or not base.get("source_curve"):
        raise ValueError("Expected an explicit source curve and implicit lossy handling")
    rows = {}
    for setting in (None, False, True):
        name = "auto" if setting is None else str(setting).lower()
        grade = root / (name + ".json")
        grade.write_text(json.dumps(base if setting is None else dict(base, lossy_source=setting)))
        for route in ("video","batch"):
            stem = route + "_" + name
            dst = root / (stem+".mkv")
            opts = dict(grade=str(grade),format="ffv1rgb16",audio="none",dynamic_metadata="off",
                        input_transfer=FIELDS["transfer"])
            proc, _ = export(root,stem,route,src,dst,grade,opts)
            proc.check_returncode()
            meta = json.loads(Path(str(dst)+".json").read_bytes())
            if meta["input_contract"] != FIELDS or not meta["qc"]["passed"] or meta["timing"]["frames"] != 4:
                raise ValueError(stem)
            rows[stem] = dict(sha256=pixels(dst),clean_skies=meta.get("clean_skies"))
    parity = {key: rows["video_"+key]["sha256"] == rows["batch_"+key]["sha256"]
              for key in ("auto","false","true")}
    return dict(cli=hashlib.sha256(CLI.read_bytes()).hexdigest(), input=hashlib.sha256(src.read_bytes()).hexdigest(),
                tags=tags, grade=base, rows=rows, parity=parity)


if __name__ == "__main__":
    data = run(Path(sys.argv[1]).resolve())
    with Path(sys.argv[2]).open("x") as f:
        json.dump(data, f, indent=2)
    print(data["parity"])
    sys.exit(0 if all(data["parity"].values()) else 1)
