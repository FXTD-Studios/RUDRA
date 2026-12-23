"""Development-only truth-assisted feasibility check. Never use as a renderer."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import cv2
import numpy as np

from pipeline import render_hdri_moves as moves, sdr_paths
from tools.h0 import dev_screen as screen, h9_report
from tools.h0.h9_support import MANIFEST, inputs, primary, s10
from tools.h0.h13_bounded import h, prev

REG = prev.ROOT / "configs/experiments/h14_feasibility_1_5.json"
LOOKS = ("aces1", "aces2")
ARMS = ("hard", "feather")


def panel():
    old = (prev.ROOT / "reports/h0/h9_aces.jsonl").read_text().splitlines()
    used = {json.loads(line)["scene"] for line in old}
    paths = {}
    for row in inputs(MANIFEST):
        scene = row["scene_id"]
        stem = Path(row["hdr_frames"][4]).stem
        md = json.loads((MANIFEST.parent / "meta" / (stem+".json")).read_bytes())
        path = Path("G:/datasets/sources/genfill_v5/polyhaven") / Path(md["source"]).name
        if (md["stem"] != stem or scene != "tif:"+path.stem or path.suffix != ".exr"
                or paths.setdefault(scene, path) != path):
            raise ValueError(scene)
    if len(old) != 20 or len(used) != 18 or len(paths) != 43 or not used <= paths.keys():
        raise ValueError("Changed development panel")
    return [(k, paths[k]) for k in sorted(paths.keys()-used)]


def oracle(p, ref, src, codes, feather, *, extend=False):
    y, target = p @ h.W, ref @ h.W
    peak, maximum = codes.max(-1)/257., p.max(-1)
    upper = peak<250
    if extend:
        upper |= src.max(-1)<250
    mask = ((src.max(-1)>165) & (peak>165) & upper & (y>0) & (maximum<=1000))
    ev = np.log2(np.clip(target[mask]/y[mask], .25, 4.))
    if feather:
        ev *= prev.weight(codes)[mask]
    factor = np.minimum(np.exp2(ev), 1000/maximum[mask])
    out = p.copy()
    out[mask] = h.requantize(p[mask], p[mask]*factor[:, None])
    if np.any(out[mask]>h.LIMIT):
        raise ValueError("Peak violation")
    return out


def measure(light, codes, frames, truth, *, arms=ARMS, candidates=None):
    cfg = h.load_config(None)
    meters = {k:h.QaMeter(h.Encoding("rec2020", 1., "display"), cfg, None, [0])
              for k in ("shipped", *arms)}
    result = {k:dict(changed=0, original_low=0) for k in meters}
    errors = {k:[] for k in meters}
    last = {}
    for i, (p, c, src, ref) in enumerate(zip(light, codes, frames, truth, strict=True)):
        use = primary(src, ref)
        log = np.log2(np.maximum(ref @ h.W, .005))
        if i:
            motion = use & last_use & (abs(log-last_log)>.10)
        for k, meter in meters.items():
            if candidates is not None and k in candidates:
                out = candidates[k][i]
            else:
                out = p if k=="shipped" else oracle(p, ref, src, c, k=="feather", extend=k=="extended")
            err = np.log2(np.maximum(out @ h.W, .005))-log
            if i:
                errors[k].append(abs(err[motion]-last[k][motion]))
            last[k] = err
            meter.add(out.astype(np.float32), frame_number=i, source_codes=src)
            changed = np.any(out!=p, axis=-1)
            a = result[k]
            a["changed"] += int(changed.sum())
            a["original_low"] += int(((src.max(-1)<=165) & changed).sum())
            if i==4:
                a["picture"] = h.picture(out[None], ref[None], src[None])
                a["active"] = int((use & changed).sum())
        last_use, last_log = use, log
    for k, meter in meters.items():
        x = np.concatenate(errors[k])
        result[k].update(motion=float(np.quantile(x,.95)) if len(x) else None,
                         motion_pairs=len(x), bands={b:h.stats(hist,cfg) for b,hist in meter.bands.items()})
    return result


def run_scene(out, job, evaluate=measure, *, frame_count=9):
    idx, (scene, path) = job
    pano = moves.read_exr(path)
    grid = moves.ray_grid(480, 270, 75)
    linear = np.stack([np.maximum(moves.project(pano, grid, moves.rotation(88+i*.5,0,0)), 0.)
                       for i in range(frame_count)]).astype(np.float32)
    del pano
    truth = linear.astype(float) @ s10.M709_2020.T.astype(float)*203
    if not np.isfinite(truth).all():
        raise ValueError(scene)
    rows = []
    for look in LOOKS:
        frames = np.stack([np.rint(255*sdr_paths.render_codes(x, dict(path=look,render_ev=0.)))
                           for x in linear]).astype(np.uint8)
        name = f"{idx:02d}_{look}"
        n = int(primary(frames[4], truth[4]).sum())
        row = dict(clip=name, scene=scene, look=look, n=n)
        rows.append(row)
        if n<50:
            continue
        src = out/name/"sdr.mkv"
        src.parent.mkdir()
        screen.ffmpeg(["-f","rawvideo","-pix_fmt","rgb24","-s","480x270","-r","24","-i","-",
                       "-vf","scale=out_color_matrix=bt709:out_range=tv","-c:v","ffv1","-pix_fmt","yuv420p",
                       "-color_primaries","bt709","-color_trc","bt709","-colorspace","bt709",
                       "-color_range","tv",str(src)], frames.tobytes())
        screen.render(out, (name,"sdr",screen.DEFAULT))
        movie = out/name/f"sdr_{screen.DEFAULT}.mkv"
        meta = json.loads(movie.with_suffix(".part.mkv.json").read_bytes())
        if (meta["scene_cuts"]!=[0] or meta["source_curve"]!="bt1886_shoulder"
                or meta["mastering_peak_nits"]!=1000):
            raise ValueError((name,meta["scene_cuts"]))
        row.update(evaluate(screen.decode(movie,frames.shape), h.decoded(src,frames.shape), frames,truth))
    return rows


def summarize(rows):
    if len(rows) != 50 or len({r["clip"] for r in rows}) != 50:
        raise ValueError("Expected 50 distinct views")
    groups = [{r["scene"] for r in rows if r["look"] == look} for look in LOOKS]
    if len(groups[0]) != 25 or groups[0] != groups[1]:
        raise ValueError("Expected the same 25 scenes for each look")
    results = {}
    for look in LOOKS:
        eligible = [r for r in rows if r["look"] == look and r["n"] >= 50]
        results[look] = {k:h9_report.check(eligible,k) for k in ARMS} if eligible else {}
    return results


def main(out):
    cv2.setNumThreads(1)
    if screen.digest(screen.b0.CLI)!=json.loads(REG.read_bytes())["cli_sha256"]:
        raise ValueError("Wrong native CLI")
    jobs = panel()
    out.mkdir()
    screen.dump(out/(screen.DEFAULT+".json"), dict(analytic=True,source_curve=screen.DEFAULT))
    rows = []
    with (out/"rows.jsonl").open("x") as f, ThreadPoolExecutor(2) as pool:
        for pair in pool.map(lambda job:run_scene(out,job), enumerate(jobs)):
            for row in pair:
                print(json.dumps(row,allow_nan=False),file=f,flush=True)
                rows.append(row)
            print(len(rows),flush=True)
    screen.dump(out/"result.json",dict(registration=screen.digest(REG), results=summarize(rows)))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    main(parser.parse_args().out.resolve())
