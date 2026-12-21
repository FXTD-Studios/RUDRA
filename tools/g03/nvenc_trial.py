"""Isolate HEVC encoder dependence with NVENC on the same m480_hd input."""
import argparse
import json
from pathlib import Path
import subprocess

from lossless_check import digest
from preencode import g, sample_masks, score
from delivery_bands import measure


def run(root, fmt, masks):
    key = "m480_hd"
    master = root/f"{key}.master.mkv"
    feed = root/"proxy"/f"{key}.{fmt}_exact.mp4"
    g.validate_delivery(g.probe(feed), key, fmt)
    original = json.loads(feed.with_suffix(".json").read_text())["digest"]
    if digest(feed) != original:
        raise ValueError("Reference changed")
    cmd = ["ffmpeg", "-v", "error", "-xerror", "-n", "-i", feed, "-map", "0:v:0",
           "-vf", "format=p010le", "-fps_mode", "passthrough"]
    verify = cmd.copy()
    verify[verify.index("format=p010le")] += ",format=yuv420p10le"
    check = subprocess.check_output(verify + ["-f","hash","-hash","sha256","-"], text=True, env=g.b0.cli_env())
    if check.strip() != original:
        raise ValueError("P010 repack changed 10-bit codes")
    for cq in (10, 1):
        path = root/"proxy"/f"{key}.{fmt}_nv{cq}.mp4"
        args = cmd + ["-c:v","hevc_nvenc","-preset","p7","-tune","hq","-profile:v","main10",
                      "-tier","high","-level","4.1","-rc","vbr","-cq",str(cq),"-b:v","0",
                      "-maxrate","38000k","-bufsize","10000k","-multipass","fullres","-rc-lookahead","32",
                      "-color_primaries","bt2020","-color_trc","smpte2084" if fmt=="hdr10" else "arib-std-b67",
                      "-colorspace","bt2020nc","-color_range","tv","-tag:v","hvc1",path]
        subprocess.run(args, env=g.b0.cli_env(), check=True)
        info = g.probe(path)
        g.validate_delivery(info,key,fmt)
        result = dict(proxy=True,fmt=fmt,cq=cq,tier=info["tier"],level=info["level"]/30,
                      **g.bitrate(info["packets"]), **score(path,masks,fmt))
        if result["pairs"] != 17148113:
            raise ValueError("Support changed")
        print(result, flush=True)
        if result["p95"] <= g.LIMIT and result["peak_1s_mbps"] <= 50 and result["level"] <= 4.1:
            stats = measure(master,path,fmt)
            if stats["p95"] != result["p95"] or stats["totals"][::2] != [result["pairs"],20640041]:
                raise ValueError("Motion control mismatch")
            result["motion"] = stats
        path.with_suffix(".json").write_text(json.dumps(result,indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    args = parser.parse_args()
    master = args.root/"m480_hd.master.mkv"
    g.validate_native(master,"m480_hd","master")
    masks = sample_masks(master)
    for fmt in ("hlg","hdr10"):
        run(args.root,fmt,masks)
