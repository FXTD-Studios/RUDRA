"""Capture fresh G03 analytical video controls. No shared work folders or changes to the input."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import time

from tools.g13.paired_delivery import d, probe

REG = d.ROOT/"configs/experiments/g03_video_route_1_5.json"
GRADE = d.ROOT/"configs/b0_grade_1_5.json"
N = 9
CONTRACT = {"transfer": "rec709", "primaries": "rec709", "matrix": "bt709", "range": "limited"}


def video_args(cli, src, dst, fmt, work):
    cmd = [str(cli), "video", "-", str(src), "--output", str(dst), "--grade", str(GRADE),
           "--format", fmt, "--audio", "none", "--dynamic-metadata", "off", "--work-dir", str(work)]
    for k, v in CONTRACT.items():
        cmd.extend(["--input-"+k, v])
    return cmd


def capture(cmd, work, spool):
    work.mkdir()
    if spool:
        spool.mkdir()
    with (work/"render.log").open("xb") as stream, subprocess.Popen(
            cmd, stdout=stream, stderr=subprocess.STDOUT) as proc:
        index = 0
        start = time.monotonic()
        while proc.poll() is None:
            if time.monotonic()-start > 240:
                proc.kill()
                raise TimeoutError(work)
            if spool and index < N:
                name = f"{index:08d}.png"
                for f in work.glob("rudra-video-*/"+name):
                    try:
                        data = f.read_bytes()
                    except (FileNotFoundError, PermissionError):
                        continue
                    if data.endswith(bytes.fromhex("49454e44ae426082")):
                        (spool/name).write_bytes(data)
                        index += 1
                        break
            time.sleep(.02)
        if proc.returncode or (spool and index != N):
            raise ValueError((work, proc.returncode, index, (work/"render.log").read_text()[-500:]))


def run(cli, folder, out, registration=REG):
    out.mkdir()
    for name in json.loads(registration.read_bytes())["data"]:
        stem = f"tif_{name}_4k_0-8_1"
        src = folder/(stem+".sdr.mkv")
        old = json.loads((folder/(stem+".shipped.part.mkv.json")).read_bytes())
        if old["input_contract"] != CONTRACT or old["timing"]["frames"] != N:
            raise ValueError(name)
        for fmt in ("ffv1rgb16", "hdr10", "hlg"):
            key = name+"_"+fmt
            master = fmt == "ffv1rgb16"
            dst = out/(key+(".mkv" if master else ".mp4"))
            work = out/(key+"_work")
            capture(video_args(cli, src, dst, fmt, work), work, None if master else out/key)
            meta = json.loads(Path(str(dst)+".json").read_bytes())
            if (meta["input_contract"] != CONTRACT or len(meta["frames"]) != N or
                    meta["timing"]["fps"] != "24" or meta["delivery_format"] != fmt or
                    ("10-bit dither" in meta["clean_skies"]) == master):
                raise ValueError(key)
            if master:
                a = probe(dst, "gbrp16le", "pc")
                b = probe(folder/(stem+".shipped.mkv"), "gbrp16le", "pc")
                print(key, "historical match", a == b, hashlib.sha256(a).hexdigest(), flush=True)
            else:
                print(key, "captured", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for arg in ("cli", "folder", "out"):
        parser.add_argument(arg, type=Path)
    run(**vars(parser.parse_args()))
