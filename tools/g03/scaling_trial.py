"""G03 test for x265 luma scaling lists on a shared 10-bit source."""
import argparse
import json
from pathlib import Path

import dither_trial as trial
from delivery_bands import measure
from lossless_check import digest
from preencode import g
from undithered import encode_feed


def matrices(*,fine=False,weights=(4,5)):
    # Section labels follow the x265 scaling list reader.
    for size in (4,8,16,32):
        for mode in ("INTRA","INTER"):
            for plane in ("LUMA","CHROMAU","CHROMAV"):
                if size == 32 and plane != "LUMA":
                    continue
                key = f"{mode}{size}X{size}_{plane}"
                value = 8 if plane == "LUMA" else 16
                if size == 32 and mode == "INTER":
                    value = 9
                if fine:
                    value = 16
                    if plane == "LUMA" and size == 4:
                        value = weights[0] if mode == "INTRA" else weights[1]
                yield key+" ="
                for _ in range(min(size,8)):
                    yield (str(value)+",")*min(size,8)
                if size >= 16:
                    yield key+"_DC ="
                    yield str(value)+","


def run(root, fmt):
    key = "m480_hd"
    master = root/f"{key}.master.mkv"
    g.validate_native(master, key, "master")
    meta = json.loads(Path(str(master)+".json").read_text())
    feed = root/"proxy"/f"{key}.{fmt}_exact.mp4"
    g.validate_delivery(g.probe(feed), key, fmt)
    if digest(feed) != json.loads(feed.with_suffix(".json").read_text())["digest"]:
        raise ValueError("Reference bytes changed")
    controls = [json.loads((root/f"{key}.{fmt}_{label}.bands.json").read_text())
                for label in ("native", "plain_tagged")]
    path = root/"proxy"/f"{key}.{fmt}_scale89.mp4"
    args = trial.arguments(fmt, "fixed", path, g.probe(master)["rate"], meta["max_cll"], meta["max_fall"])
    import subprocess
    matrix = path.with_suffix(".txt")
    matrix.write_text(chr(10).join(matrices())+chr(10))
    args[args.index("-crf")+1] = "0"
    args[args.index("-x265-params")+1] += (
        ":vbv-maxrate=38000:vbv-bufsize=10000:level-idc=4.1:high-tier=1:aq-mode=3:qg-size=8"
        ":psy-rd=0:psy-rdoq=0:pools=6:scaling-list="+matrix.relative_to(Path.cwd()).as_posix())
    encode_feed(feed, args, path)
    log = path.with_suffix(".log").read_text(errors="replace")
    if "Unknown option" in log or "Unknown parameter" in log:
        raise ValueError(log)
    trace = subprocess.run(["ffmpeg","-v","info","-i",str(path),"-c:v","copy","-frames:v","1",
                            "-bsf:v","trace_headers","-f","null","-"],capture_output=True,check=True)
    fields = [line for line in trace.stderr.decode(errors="replace").splitlines() if "scaling_list" in line]
    path.with_suffix(".headers.txt").write_text(chr(10).join(fields))
    if not any("scaling_list_data_present_flag" in line and line.endswith("= 1") for line in fields):
        raise ValueError("Missing scaling list")
    info = g.probe(path)
    g.validate_delivery(info, key, fmt)
    stats = measure(master, path, fmt)
    if any(stats["totals"][::2] != c["totals"][::2] for c in controls):
        raise ValueError("Support changed")
    result = dict(proxy=True, format=fmt, tier=info["tier"], level=info["level"]/30,
                  **g.bitrate(info["packets"]), **stats)
    path.with_suffix(".json").write_text(json.dumps(result, indent=2))
    print({k:v for k,v in result.items() if k not in ("frames","bins")}, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    args = parser.parse_args()
    for fmt in ("hlg", "hdr10"):
        run(args.root.resolve(), fmt)
