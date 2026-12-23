"""Make a separate development edit from disjoint FXTD shots for V07."""
from collections import defaultdict
import json
from pathlib import Path
import sys

from tools.h0.check_camera_cuts import MANIFEST, encode_reel


def selection(omit=()):
    groups = defaultdict(list)
    excluded = set()
    for line in MANIFEST.read_text().splitlines():
        r = json.loads(line)
        anchor = Path(r["source_path"])
        if r["split"] == "val":
            excluded.add(anchor.parent)
        elif (r["split"],r["source_encoding"],r["source_gamut"]) == ("train","linear","rwg"):
            groups[r["scene_id"]].append(anchor)
    result = {}
    for name in ("lab","manchale"):
        used = 0
        for scene, samples in sorted(groups.items()):
            if name not in scene or scene in omit:
                continue
            anchor = samples[len(samples)//2]
            if anchor.parent in excluded:
                continue
            length = (10,15,12,17,14)[used%5]
            files = sorted(anchor.parent.glob("*.exr"))
            if anchor not in files:
                continue
            start = files.index(anchor) - length//2
            if start < 0 or start + length > len(files):
                continue
            result[scene] = (anchor,length)
            excluded.add(anchor.parent)
            used += 1
            if used == 10:
                break
        if used != 10:
            raise ValueError(name)
    return result


if __name__ == "__main__":
    root = Path(sys.argv[1]).resolve()
    root.mkdir()
    omit = json.loads((Path(sys.argv[2])/"lengths.json").read_bytes()) if len(sys.argv)>2 else {}
    shots = selection(omit)
    (root/"lengths.json").write_text(json.dumps({s:v[1] for s,v in sorted(shots.items())}))
    encode_reel(root, shots)
