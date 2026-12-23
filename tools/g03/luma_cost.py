"""Measure HEVC lossless Y cost with constant Cb/Cr. Diagnostic only."""
import argparse
from pathlib import Path
import json
import subprocess
import tempfile

from lossless_check import digest
from preencode import g


def y_hash(path):
    return subprocess.check_output(["ffmpeg","-v","error","-xerror","-i",path,"-map","0:v:0",
                                    "-vf","extractplanes=y","-fps_mode","passthrough",
                                    "-f","hash","-hash","sha256","-"], text=True, env=g.b0.cli_env()).strip()


def measure(root, fmt):
    key = "m480_hd"
    source = root/"proxy"/f"{key}.{fmt}_exact.mp4"
    control = json.loads(source.with_suffix(".json").read_text())
    if digest(source) != control["digest"]:
        raise ValueError("Reference changed")
    g.validate_delivery(g.probe(source), key, fmt)
    transfer = "arib-std-b67" if fmt == "hlg" else "smpte2084"
    with tempfile.TemporaryDirectory() as temp:
        movie = Path(temp)/"neutral.mp4"
        subprocess.run(["ffmpeg","-v","error","-xerror","-i",source,"-map","0:v:0",
                        "-vf","lutyuv=u=512:v=512","-c:v","libx265","-preset","medium",
                        "-x265-params","lossless=1:repeat-headers=1:log-level=error",
                        "-pix_fmt","yuv420p10le","-color_range","tv","-colorspace","bt2020nc",
                        "-color_trc",transfer,"-color_primaries","bt2020","-tag:v","hvc1",
                        "-fps_mode","passthrough",movie], check=True, env=g.b0.cli_env())
        info = g.probe(movie)
        g.validate_delivery(info,key,fmt)
        y = y_hash(movie)
        if y != y_hash(source):
            raise ValueError("Luma changed")
        neutral = subprocess.check_output(["ffmpeg","-v","error","-xerror","-i",movie,
                    "-vf","lutyuv=u=512:v=512","-fps_mode","passthrough","-pix_fmt","yuv420p10le",
                    "-f","hash","-hash","sha256","-"], text=True, env=g.b0.cli_env()).strip()
        if neutral != digest(movie):
            raise ValueError("Non-neutral chroma")
        result = dict(format=fmt, y_sha256=y, frames=len(info["packets"]),
                      full_peak=control["peak_1s_mbps"], **g.bitrate(info["packets"]))
    print(result, flush=True)
    (root/f"{key}.{fmt}.y_cost.json").write_text(json.dumps(result,indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    args = parser.parse_args()
    for transfer in ("hlg","hdr10"):
        measure(args.root,transfer)
