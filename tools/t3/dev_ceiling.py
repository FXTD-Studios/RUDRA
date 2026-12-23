"""Audit storage clipping in the mix2 development partition only."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import math
from pathlib import Path

from tools.t3.shadow_input import MANIFEST, inputs, sc


def check(md, stem, number, ceiling):
    peak, fraction = md["peak_nits"], md["clipped_fraction"]
    if (md["stem"] != stem or 1000*md["clip"]+md["frame"] != number
            or not math.isfinite(peak) or peak < 0 or not 0 <= fraction <= 1
            or md["storage_ceiling_nits"] != ceiling or (peak > ceiling) != (fraction > 0)):
        raise ValueError("Invalid frame metadata "+stem)
    return fraction


def audit(row, ceiling):
    fractions = []
    if len(set(row["frame_numbers"])) != 9 or len(row["frame_numbers"]) != 9:
        raise ValueError(row["clip_id"])
    for sp, tp, n in zip(row["sdr_frames"], row["hdr_frames"], row["frame_numbers"], strict=True):
        stem = Path(sp).stem
        if stem != Path(tp).stem:
            raise ValueError(stem)
        md = json.loads((MANIFEST.parent/"meta"/(stem+".json")).read_bytes())
        fractions.append(check(md, stem, n, ceiling))
    return dict(clip=sc.sd.name_of(row), scene=row["scene_id"], fractions=fractions,
                failed=any(fractions))


def run():
    rows = list(inputs(MANIFEST))
    cfg = json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"]
    ceiling = cfg["ceiling_nits"]
    if (len(rows) != 86 or len({sc.sd.name_of(r) for r in rows}) != 86 or
            cfg["diffuse_white_nits"] != 203 or not math.isfinite(ceiling) or ceiling <= 0):
        raise ValueError("Invalid corpus")
    with ThreadPoolExecutor(max_workers=6) as pool:
        clips = list(pool.map(lambda r: audit(r, ceiling), rows))
    failed = [r for r in clips if r["failed"]]
    fractions = [f for r in clips for f in r["fractions"]]
    return dict(clips=len(clips), scenes=len({r["scene"] for r in clips}), frames=len(fractions),
                failed_clips=len(failed), affected_scenes=len({r["scene"] for r in failed}),
                affected_frames=sum(f > 0 for f in fractions), max_fraction=max(fractions),
                ceiling=ceiling, passed=not failed, rows=clips)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out", type=Path)
    result = run()
    with parser.parse_args().out.open("x") as f:
        json.dump(result, f, indent=2, allow_nan=False)
    print({k:v for k,v in result.items() if k != "rows"})
