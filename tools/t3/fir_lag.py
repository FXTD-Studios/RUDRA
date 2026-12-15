"""G02 non-recursive pilot lag on the same 18 synthetic stimuli as the previous amendment."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import subprocess

import numpy as np

from tools.t3.shadow_fir import LUT, ShadowHistory, requantize, sc
from tools.t3.shadow_input import FOLDER, decoded


def response(baseline, candidate, end):
    a, b = np.asarray(baseline), np.asarray(candidate)
    la, lb = (sc.settle_lag(x, end, .01) for x in (a, b))
    stable = all(np.max(np.abs(x[-8:]-x[-8:].mean())) <= .01 for x in (a, b))
    return dict(shipped=la, candidate=lb, extra=lb-la, stable=bool(stable),
                gaps=[float(b[end+i]-a[end+i]) for i in (4, 8, 12)], passed=bool(stable and lb-la <= 2))


def measure(row):
    name = row["clip"]
    if not name.startswith("synth96_tif_") or Path(name).name != name or "tears" in name.lower():
        raise ValueError(name)
    master = FOLDER/(name+".shipped.mkv")
    with master.open("rb") as f:
        if hashlib.file_digest(f, "sha256").hexdigest() != row["sha256"]:
            raise ValueError("Changed master")
    meta = json.loads(master.with_suffix(".part.mkv.json").read_bytes())
    if (float(meta["timing"]["fps"]) != 24 or meta["timing"]["frames"] != 96
            or meta["temporal_smoothing"] != .25 or Path(meta["source"]).name != name+".sdr.mkv"):
        raise ValueError("Changed metadata")
    codes = decoded(FOLDER/(name+".sdr.mkv"), (96, 720, 1280, 3))
    peak = codes[-1].max(-1)/65535.
    mask = (peak > .02) & (peak < 64/255)
    count = int(mask.sum())
    end = sc.change_end(sc.SYNTH[row["key"]][0])
    cmd = ["ffmpeg", "-nostdin", "-v", "error", "-threads", "2", "-i", str(master),
           "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"]
    hist = ShadowHistory()
    whole, local = [[], []], [[], []]
    with subprocess.Popen(cmd, stdout=subprocess.PIPE) as proc:
        for i, code in enumerate(codes):
            data = proc.stdout.read(720*1280*6)
            rgb = LUT[np.frombuffer(data, "<u2").reshape(720, 1280, 3)]
            new = requantize(rgb, hist.apply(rgb, code, i in meta["scene_cuts"]))
            for j, img in enumerate((rgb, new)):
                value = np.log2(np.maximum(img @ sc.W2020, 1e-4))
                whole[j].append(float(value.mean()))
                if count >= 1000:
                    local[j].append(float(value[mask].mean()))
        trailing = proc.stdout.read()
    if proc.returncode or trailing or [round(x, 4) for x in whole[0]] != row["series"]:
        raise ValueError("Changed historical series "+name)
    score = response(*whole, end)
    if score["shipped"] != row["lag"]:
        raise ValueError("Changed lag")
    roi = response(*local, end) if count >= 1000 else None
    print(name, score["extra"], roi["extra"] if roi else None, flush=True)
    return dict(clip=name, key=row["key"], pixels=count, whole=score, shadows=roi)


def run(out):
    old = json.loads((sc.REPO/"reports/h0/lag96.json").read_bytes())
    jobs = [r for r in old["rows"] if r["variant"] == "shipped"]
    if len(jobs) != 18 or len({r["clip"] for r in jobs}) != 18:
        raise ValueError("Missing synthetic stimuli")
    with ThreadPoolExecutor(max_workers=5) as pool:
        rows = list(pool.map(measure, jobs))
    complete = {r["key"] for r in rows if r["shadows"]} == set(sc.SYNTH)
    passed = complete and all(r["whole"]["passed"] and (not r["shadows"] or r["shadows"]["passed"]) for r in rows)
    with out.open("x") as f:
        json.dump(dict(rows=rows, complete=complete, passed=passed), f, indent=2, allow_nan=False)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out", type=Path)
    run(parser.parse_args().out)
