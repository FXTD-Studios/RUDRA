"""Freeze disjoint H49 development inputs with the original H14 native pipeline."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path

from tools.h0.h18_cache import a, save

REG = a.REG.with_name("h49_edges_1_5.json")
SOURCE = Path("G:/datasets/sources/genfill_v5/polyhaven")


def selection(rows, *, start=0):
    train, excluded = set(), set()
    for row in rows:
        group = train if row["split"] == "train" else excluded
        group.add(row["scene_id"])
    if train & excluded or len(train) != 416:
        raise ValueError("Overlapping or changed train scenes")
    if start < 0 or start + 32 > len(train):
        raise ValueError("Incomplete scene block")
    return sorted(train, key=lambda s: hashlib.sha256(s.encode()).digest())[start:start + 32]


def jobs(reg=REG):
    cfg = json.loads(reg.read_bytes())
    for path, key in [(a.MANIFEST, "manifest_sha256"), (a.screen.b0.CLI, "cli_sha256")]:
        if a.screen.digest(path) != cfg[key]:
            raise ValueError(key)
    scenes = selection(map(json.loads, a.MANIFEST.read_bytes().splitlines()), start=cfg.get("start", 0))
    return [(scene, SOURCE / (scene.removeprefix("tif:") + ".exr")) for scene in scenes]


def cache(out, reg=REG):
    a.cv2.setNumThreads(1)
    if not all(a.sdr_paths.ocio_available(look) for look in a.LOOKS):
        raise RuntimeError("Both ACES looks require the OCIO 2.6 development environment")
    items = jobs(reg)
    out.mkdir()
    a.screen.dump(out / (a.screen.DEFAULT + ".json"),
                  dict(analytic=True, source_curve=a.screen.DEFAULT))
    sources = {scene: a.screen.digest(path) for scene, path in items}
    if len(set(sources.values())) != len(items):
        raise ValueError("Duplicate input")
    a.screen.dump(out / "sources.json", sources)

    def prepare(job):
        i, (scene, path) = job
        # run_scene calls evaluate only for eligible views, after their folder exists.
        def capture(*arrays):
            pending = [out / f"{i:02d}_{look}" for look in a.LOOKS
                       if (out / f"{i:02d}_{look}").is_dir()
                       and not (out / f"{i:02d}_{look}" / "inputs").exists()]
            if len(pending) != 1:
                raise ValueError("Ambiguous input folder")
            return dict(hashes=save(pending[0] / "inputs", arrays))

        pair = a.run_scene(out, job, capture)
        if a.screen.digest(path) != sources[scene]:
            raise ValueError("Source changed during render")
        return pair

    rows = []
    with ThreadPoolExecutor(3) as pool:
        for pair in pool.map(prepare, enumerate(items)):
            rows.extend(pair)
            print(len(rows), flush=True)
    a.screen.dump(out / "manifest.json", dict(registration=a.screen.digest(reg),
                  sources=a.screen.digest(out / "sources.json"), rows=rows))


if __name__ == "__main__":
    import sys
    cache(Path(sys.argv[1]).resolve())
