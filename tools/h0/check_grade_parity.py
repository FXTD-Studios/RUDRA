"""Compare effective settings and decoded video, including old queues with omitted defaults."""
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
            rows[stem] = dict(sha256=pixels(dst), clean_skies=meta["clean_skies"],
                              source_curve=meta["source_curve"], lossy_source=meta["lossy_source"],
                              max_cll=meta["max_cll"], max_fall=meta["max_fall"],
                              temporal_smoothing=meta["temporal_smoothing"])
    parity = {key: rows["video_"+key] == rows["batch_"+key]
              for key in ("auto","false","true")}
    parity["codec_default"] = (rows["video_auto"] == rows["video_true"]
                               and rows["video_true"]["lossy_source"] is True
                               and rows["video_false"]["lossy_source"] is False
                               and rows["video_true"]["sha256"] != rows["video_false"]["sha256"])
    parity["curve"] = all(r["source_curve"] == base["source_curve"] for r in rows.values())
    return dict(cli=hashlib.sha256(CLI.read_bytes()).hexdigest(), input=hashlib.sha256(src.read_bytes()).hexdigest(),
                tags=tags, grade=base, rows=rows, parity=parity)


if __name__ == "__main__":
    data = run(Path(sys.argv[1]).resolve())
    with Path(sys.argv[2]).open("x") as f:
        json.dump(data, f, indent=2)
    print(data["parity"])
    sys.exit(0 if all(data["parity"].values()) else 1)
