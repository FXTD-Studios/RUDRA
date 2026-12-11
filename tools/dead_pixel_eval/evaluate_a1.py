"""A1 (10 Dec 2026): score the dead pixel finder on gen_stream.py sequences, reading frames as the app does.

evaluate.py (5 Dec) fed the finder rgb24 always. The app decodes an 8-bit source as 8 bits and a deeper one at 16 bits
(a 10-bit movie becomes 16-bit PNG frames), so the PRIMARY reading here is 'app'; 'rgb24' is the 5 Dec reading, kept
for comparison. Encodes, the 12 picks, visibility and matching are evaluate.py's own functions.

usage: evaluate_a1.py SEQDIR FINDER --json OUT [--deliveries ...] [--models pixel,bayer] [--readings app,rgb24]
"""
import argparse, json, os, subprocess, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import evaluate as ev  # noqa: E402

BAD_READS = []   # every ffmpeg call that reported a damaged read (FFV1 slice CRC, bytestream mismatch) and was redone


def ffmpeg(args, out_bytes):
    """Run ffmpeg; redo it (up to 4 tries) when it reports a damaged read. On the Cowork VM, reads of the D: mount
    were seen to come back damaged now and then; FFV1's slice CRCs catch it, so no result is built on a bad read."""
    for attempt in range(4):
        r = subprocess.run(["ffmpeg", "-v", "error"] + args, capture_output=True)
        err = r.stderr.decode(errors="replace")
        if r.returncode == 0 and not any(t in err.lower() for t in ("crc", "mismatch", "invalid", "error")):
            return r.stdout if out_bytes else None
        BAD_READS.append({"args": " ".join(args)[-160:], "attempt": attempt, "stderr": err[:200]})
    raise RuntimeError("ffmpeg kept reporting damaged reads: " + err[:300])


def _decode(path, idx, fmt):
    """evaluate.decode with -vsync 0 on ffmpeg 4.x (which has no -fps_mode), checked for damaged reads."""
    sel = "+".join(f"eq(n\\,{i})" for i in idx)
    return ffmpeg(["-i", path, "-vf", f"select='{sel}'"] + PASS + ["-f", "rawvideo", "-pix_fmt", fmt, "-"], True)


_help = subprocess.run(["ffmpeg", "-hide_banner", "-h", "full"], capture_output=True, text=True).stdout
PASS = ["-fps_mode", "passthrough"] if "-fps_mode" in _help else ["-vsync", "0"]
ev.decode = _decode


def _encode(src, dst, args):
    """evaluate.encode, but written under a temporary name and renamed when complete, so a run cut off mid-encode
    (the VM's calls end at 3 minutes) never leaves a partial file that a resumed run would take as done."""
    if args is None or os.path.exists(dst):
        return
    root, ext = os.path.splitext(dst)
    part = f"{root}.part{os.getpid()}{ext}"   # own name: an orphaned encoder from a stopped step cannot share it
    ffmpeg(["-y", "-i", src] + args + [part], False)
    os.replace(part, dst)


ev.encode = _encode

DEEP = {"lossless": True, "prores422": True, "h264_cam": False, "h264_web": False, "hevc_web": True}


def run_finder(finder, raw, tmp, w, h, bpc):
    with open(tmp, "wb") as f:
        f.write(raw)
    t = time.time()
    out = subprocess.run([finder, str(w), str(h), tmp, str(bpc)], check=True, capture_output=True, text=True).stdout
    dt = time.time() - t
    det, info = [], ""
    for line in out.splitlines():
        if line.startswith("#"):
            info = line[1:].strip()
            continue
        p = line.split()
        det.append((int(p[0]), int(p[1]), int(p[2]), int(p[8]) if len(p) > 8 else 0))
    return det, info, dt


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("seq"); ap.add_argument("finder"); ap.add_argument("--json", required=True)
    ap.add_argument("--deliveries", default=",".join(ev.DELIVERIES)); ap.add_argument("--models", default="pixel,bayer")
    ap.add_argument("--readings", default="app,rgb24")
    a = ap.parse_args()
    meta = json.load(open(os.path.join(a.seq, "meta.json")))
    w, h, n = meta["width"], meta["height"], meta["frames"]
    ev.W, ev.H = w, h
    faults = json.load(open(os.path.join(a.seq, "faults.json")))
    idx = ev.picks(n)
    results = json.load(open(a.json)) if os.path.exists(a.json) else []
    done = {(r["model"], r["delivery"], r["reading"]) for r in results}
    tmp = os.path.join(a.seq, "_frames.raw")
    for model in a.models.split(","):
        for dname in a.deliveries.split(","):
            todo = [rd for rd in a.readings.split(",") if (model, dname, rd) not in done]
            if not todo:
                continue
            args = ev.DELIVERIES[dname]
            paths = {}
            for kind in ("clean", "fault"):
                src = os.path.join(a.seq, f"{model}_{kind}.mkv")
                dst = src if args is None else os.path.join(a.seq, f"{model}_{kind}.{dname}.{'mov' if 'prores' in dname else 'mkv'}")
                ev.encode(src, dst, args)
                paths[kind] = dst
            vis_cache = os.path.join(a.seq, f"vis_{model}_{dname}.json")
            if os.path.exists(vis_cache):
                vis = json.load(open(vis_cache))
            else:
                vis = ev.visibility(ev.decode(paths["clean"], idx, "rgb48le"), ev.decode(paths["fault"], idx, "rgb48le"), faults, len(idx))
                json.dump(vis, open(vis_cache, "w"))
            for reading in todo:
                deep = reading == "app" and DEEP[dname]
                fmt, bpc = ("rgb48le", 2) if deep else ("rgb24", 1)
                det_f, info_f, dt_f = run_finder(a.finder, ev.decode(paths["fault"], idx, fmt), tmp, w, h, bpc)
                det_c, info_c, dt_c = run_finder(a.finder, ev.decode(paths["clean"], idx, fmt), tmp, w, h, bpc)
                hit, fp = ev.match(det_f, faults)
                near = lambda d: any(abs(f["x"] - d[0]) <= 2 and abs(f["y"] - d[1]) <= 2 for f in faults)
                visible = [v >= ev.VIS for v in vis]
                obvious = [v >= 0.15 for v in vis]
                row = {"shot": meta["master"], "static": meta["static"], "model": model, "delivery": dname,
                       "reading": reading, "bits_read": 16 if deep else 8, "faults": len(faults),
                       "visible": sum(visible), "found_visible": sum(x and v for x, v in zip(hit, visible)),
                       "obvious": sum(obvious), "found_obvious": sum(x and v for x, v in zip(hit, obvious)),
                       "found_any": sum(hit), "reported": len(det_f),
                       "false_with_faults": fp,
                       "false_with_faults_undoubted": sum(1 for d in det_f if not near(d) and not d[3]),
                       "false_on_clean": len(det_c),
                       "false_on_clean_undoubted": sum(1 for d in det_c if not d[3]),
                       "true_doubted": sum(1 for d in det_f if d[3] and near(d)),
                       "finder_info_fault": info_f, "finder_info_clean": info_c,
                       "finder_seconds": round(dt_f + dt_c, 2),
                       "det_fault": [list(d) for d in det_f], "det_clean": [list(d) for d in det_c],
                       "per_fault": [{"kind": f["kind"], "vis": round(v, 4), "hit": bool(x)} for f, v, x in zip(faults, vis, hit)]}
                row["bad_reads_redone"] = len(BAD_READS)
                results.append(row)
                json.dump(results, open(a.json, "w"), indent=1)
                print(f"{meta['master']:14s} {model:5s} {dname:9s} {reading:5s} visible {row['found_visible']:2d}/{row['visible']:2d} "
                      f"obvious {row['found_obvious']:2d}/{row['obvious']:2d} false {fp} (undoubted {row['false_with_faults_undoubted']}) "
                      f"clean {row['false_on_clean']} (undoubted {row['false_on_clean_undoubted']}) {row['finder_seconds']}s", flush=True)
    if os.path.exists(tmp):
        try:
            os.replace(tmp, tmp + ".old")
        except OSError:
            pass


if __name__ == "__main__":
    main()
