"""Check the lossless and log formats on direct, native Queue and Python Queue paths.

Run with RUDRA_NATIVE_VIDEO pointing at the candidate and its FFmpeg on PATH.
"""
import argparse
import json
import os
from pathlib import Path

from rudra import batch
from tools.h0.check_partial_colour import CLI, FIELDS, GRADE, export, fixture, pixels


def verify(root):
    root.mkdir(parents=True)
    os.environ["RUDRA_NATIVE"] = str(CLI)
    source, _ = fixture(root, "transfer")
    grade = root / "grade.json"
    grade.write_bytes(GRADE.read_bytes())
    results = {}
    for target in ("ffv1rgb16", "rgb16mov", "prores422hq_acescct", "prores422hq_logc4",
                   "prores4444_acescct", "prores4444_logc4"):
        options = {"input-transfer": FIELDS["transfer"], "grade": str(grade), "format": target,
                   "dynamic-metadata": "off", "audio": "none"}
        rows = {}
        for route in ("video", "batch", "python"):
            stem = f"{target}_{route}"
            output = root / (stem + (".mkv" if target == "ffv1rgb16" else ".mov"))
            if route == "python":
                spec = json.loads((root / f"{target}_batch.queue.json").read_bytes())
                spec["jobs"][0]["output"] = str(output)
                queue = root / (stem + ".queue.json")
                queue.write_text(json.dumps(spec))
                if batch.run_queue(queue):
                    raise RuntimeError(f"Python Queue failed for {target}")
            else:
                proc, _ = export(root, stem, route, source, output, grade, options)
                if proc.returncode:
                    raise RuntimeError(f"{stem} failed with {proc.returncode}: {proc.stderr}")
            report = json.loads(Path(str(output) + ".json").read_bytes())
            if report["input_contract"] != FIELDS or not report["qc"]["passed"]:
                raise ValueError(f"Unexpected source or QC failure for {stem}")
            rows[route] = dict(sha256=pixels(output), curve=report["source_curve"],
                               lossy=report["lossy_source"], hold=report["temporal_smoothing"])
        if rows["video"] != rows["batch"] or rows["batch"] != rows["python"]:
            raise ValueError(f"Export mismatch for {target}: {rows}")
        results[target] = rows
        print(target, "matched", flush=True)
    (root / "results.json").write_text(json.dumps(results, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    verify(parser.parse_args().folder.resolve())
