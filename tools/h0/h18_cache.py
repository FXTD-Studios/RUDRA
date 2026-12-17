"""H18 development cache. Persist exact inputs before any paired evaluation."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0 import h16_boundary as h16, h17_still as h17

a = h16.a
REG = a.REG.with_name("h18_cached_1_5.json")
KEYS = ("light","codes","frames","truth")


def save(folder, arrays):
    folder.mkdir()
    hashes = {}
    for key,x in zip(KEYS,arrays,strict=True):
        path = folder/(key+".npy")
        np.save(path,x,allow_pickle=False)
        hashes[key] = a.screen.digest(path)
    return hashes


def load(folder,hashes):
    arrays = []
    for key in KEYS:
        path = folder/(key+".npy")
        if a.screen.digest(path)!=hashes[key]:
            raise ValueError("Input hash mismatch: "+key)
        arrays.append(np.load(path,mmap_mode="r",allow_pickle=False))
    return tuple(arrays)


def cache_scene(out,job,old):
    names = iter(r["clip"] for r in old if r["n"]>=50)

    def cache(*arrays):
        return dict(hashes=save(out/next(names)/"inputs",arrays))

    rows = a.run_scene(out,job,cache)
    for row,baseline in zip(rows,old,strict=True):
        if any(row[k]!=baseline[k] for k in ("scene","clip","look","n")):
            raise ValueError("Panel drift: "+row["clip"])
    return rows


def main(out):
    a.cv2.setNumThreads(1)
    cli = a.screen.digest(a.screen.b0.CLI)
    base = a.screen.digest(h17.BASE)
    if cli!=json.loads(a.REG.read_bytes())["cli_sha256"] or base!=json.loads(
            h17.BASE.with_name("result.json").read_bytes())["rows"]:
        raise ValueError("Changed binary or H16 baseline")
    old = list(map(json.loads,h17.BASE.read_text().splitlines()))
    jobs = list(enumerate(a.panel()))
    if len(old)!=50 or len(jobs)!=25:
        raise ValueError("Panel size")
    out.mkdir()
    a.screen.dump(out/(a.screen.DEFAULT+".json"),dict(analytic=True,source_curve=a.screen.DEFAULT))

    def run(job):
        i = 2*job[0]
        return cache_scene(out,job,old[i:i+2])

    rows = []
    with ThreadPoolExecutor(2) as pool:
        for pair in pool.map(run,jobs):
            rows.extend(pair)
            print(len(rows),flush=True)
    a.screen.dump(out/"manifest.json",dict(cli=cli,registration=a.screen.digest(REG),baseline=base,rows=rows))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    main(parser.parse_args().out.resolve())
