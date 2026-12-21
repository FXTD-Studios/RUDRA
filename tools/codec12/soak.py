"""Encode one minute per profile in temporary storage. Use stock FFmpeg for readback."""
import json
import shutil
import subprocess as sp
import sys
import tempfile
import time
from pathlib import Path


def verify(helper, profile, pix, ext, expected):
    count = 1440
    with tempfile.TemporaryDirectory(prefix="rudra-uhd-") as folder:
        if shutil.disk_usage(folder).free < 16 * 1024**3:
            raise RuntimeError("Need 16 GiB free in the temporary directory")
        path = Path(folder) / ("test." + ext)
        start = time.monotonic()
        args = ["-qscale:v", "1", "-vendor", "RUDR"] if ext == "mov" else ["-color_range", "tv"]
        with sp.Popen(["ffmpeg", "-v", "error", "-f", "lavfi", "-i",
                       "testsrc2=size=3840x2160:rate=24000/1001", "-frames:v", str(count),
                       "-pix_fmt", pix, "-f", "rawvideo", "pipe:1"], stdout=sp.PIPE) as source:
            try:
                sp.run([helper, "-v", "error", "-f", "rawvideo", "-s", "3840x2160", "-r", "24000/1001",
                        "-pix_fmt", pix, "-i", "pipe:0", "-c:v", "prores_ks" if ext == "mov" else "dnxhd",
                        "-profile:v", profile, "-pix_fmt", "+" + pix, *args, "-timecode", "01:02:03:04",
                        path], stdin=source.stdout, check=True)
            finally:
                source.stdout.close()
            if source.wait():
                raise RuntimeError("Source generation failed")
        print(profile, path.stat().st_size, "bytes", round(time.monotonic()-start, 2), "seconds to encode", flush=True)
        meta = json.loads(sp.check_output(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
            "stream=width,height,profile,pix_fmt,r_frame_rate:stream_tags=timecode:format_tags=timecode",
            "-of", "json", path]))
        s = meta["streams"][0]
        stamp = s.get("tags", {}).get("timecode") or meta["format"]["tags"]["timecode"]
        if (s["width"], s["height"], s["profile"], s["pix_fmt"], s["r_frame_rate"], stamp) != (
                3840, 2160, expected, pix, "24000/1001", "01:02:03:04"):
            raise ValueError(meta)
        progress = sp.check_output(["ffmpeg", "-v", "error", "-xerror", "-i", path, "-map", "0:v:0",
            "-fps_mode", "passthrough", "-progress", "pipe:1", "-f", "null", "-"], text=True)
        frames = [int(x.split("=")[1]) for x in progress.splitlines() if x.startswith("frame=")]
        if not frames or frames[-1] != count:
            raise ValueError(progress[-500:])
        print(expected, frames[-1], "frames decoded", pix, stamp, "PASS", flush=True)


if __name__ == "__main__":
    exe = Path(sys.argv[1]).resolve(strict=True)
    verify(exe, "dnxhr_444", "yuv444p12le", "mxf", "DNXHR 444")
    verify(exe, "dnxhr_hqx", "yuv422p12le", "mxf", "DNXHR HQX")
    verify(exe, "5", "yuv444p12le", "mov", "XQ")
