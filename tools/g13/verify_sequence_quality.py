"""Check the native CLI against the registered G03 captured-YUV results."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

from tools.g13.isolate import FIT, CONFIRM, raw
from tools.g13.paired_delivery import TRANSFERS, decode


def run(cli, fixtures, results, out):
    rows = [json.loads(line) for line in results.read_bytes().splitlines()]
    expected = {(r["clip"], r["target"], r["arm"]): r for r in rows}
    if len(expected) != 28 or len(rows) != 28:
        raise ValueError("Incomplete arm coverage")
    out.mkdir()
    with (out/"verified.jsonl").open("x") as log:
        for name in FIT + CONFIRM:
            for target in TRANSFERS:
                for arm in (("qp4", "shipped") if name in ("fade", "artist_workshop") else ("qp4",)):
                    ref = expected[name, target, arm]
                    dst = out/f"{name}_{target}_{arm}"
                    cmd = [str(cli), "deliver", str(fixtures/name), "--output", str(dst), "--target", target,
                           "--strict-colour", "--source-space", "rec2020", "--nits-scale", "1",
                           "--peak-nits", "1000", "--fps", "24", "--qa-report", "on"]
                    if arm == "qp4":
                        if not ref["qualifies"]:
                            raise ValueError("Unqualified candidate")
                        cmd.extend(["--hevc-quality", "qp4"])
                    info = json.loads(subprocess.check_output(cmd, timeout=180))
                    movie = Path(info["file"])
                    qa = json.loads(Path(f"{dst}_qa.json").read_bytes())["render"]
                    digest = hashlib.sha256(movie.read_bytes()).hexdigest()
                    decoded = hashlib.sha256(raw(movie)).hexdigest()
                    shape = (32, 128, 256) if name == "fade" else (9, 720, 1280)
                    decode(movie, target, shape)
                    if (not info["tags_verified"] or info.get("hevc_quality", "shipped") != arm or
                            info["frames"] != shape[0] or qa["frames"] != shape[0] or
                            qa["measurement_stage"] != "linear_pre_encode" or qa["sha256"] != digest or
                            ref["decoded"] != decoded):
                        raise ValueError(f"Mismatch {name} {target} {arm}")
                    log.write(json.dumps(dict(clip=name, target=target, arm=arm, digest=digest,
                                              decoded=decoded, bytes=movie.stat().st_size))+"\n")
                    log.flush()
                    print(name, target, arm, "verified", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for arg in ("cli", "fixtures", "results", "out"):
        parser.add_argument(arg, type=Path)
    run(**vars(parser.parse_args()))
