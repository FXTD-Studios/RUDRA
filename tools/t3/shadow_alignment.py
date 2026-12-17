"""Separate codec replay diagnostic. Never shift a benchmark image."""
import argparse
import json
from pathlib import Path
import subprocess

import cv2
import numpy as np

from tools.t3.shadow_scale import shifts, CLIP, selection, MANIFEST, hdr_io, sdr_paths
from pipeline import damage


def centered(errors):
    return bool(errors[0] < min(errors[1:]))


def replay():
    _, row, _ = next(r for r in selection() if r[0] == CLIP)
    storage = hdr_io.HDRStorage.from_dict(json.loads((MANIFEST.parent/"_ingest_config.json").read_bytes())["storage"])
    frames = []
    for sp, tp in zip(row["sdr_frames"], row["hdr_frames"], strict=True):
        md = json.loads((MANIFEST.parent/"meta"/(Path(sp).stem+".json")).read_bytes())
        if md["stem"] != Path(tp).stem or md["pose"]["ev"] != 0:
            raise ValueError("Mismatched frame")
        recipe = md["sdr_render"]
        src, raw = (cv2.cvtColor(cv2.imread(p, cv2.IMREAD_UNCHANGED), cv2.COLOR_BGR2RGB) for p in (sp, tp))
        clean = np.rint(sdr_paths.render_codes(hdr_io.decode_hdr_u16(raw, storage), recipe)*255).astype(np.uint8)
        recoded = damage.apply_damage(clean, recipe["damage"])
        frames.append(dict(frame=md["frame"], clean_stored=shifts(clean, src),
                           replay_stored=shifts(recoded, src), clean_replay=shifts(clean, recoded)))
    if len(frames) != 9:
        raise ValueError("Missing frame")
    means = {k: np.mean([r[k] for r in frames], axis=0).tolist()
             for k in ("clean_stored", "replay_stored", "clean_replay")}
    passed = all(centered(r["replay_stored"]) for r in frames+[means])
    build = subprocess.check_output(["ffmpeg", "-version"], text=True).splitlines()[0]
    return dict(ffmpeg=build, offsets=["center", "up", "down", "left", "right"],
                frames=frames, means=means, passed=passed)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    result = replay()
    with args.out.open("x") as out:
        json.dump(result, out, indent=2, allow_nan=False)
    print(result["means"], result["passed"])
