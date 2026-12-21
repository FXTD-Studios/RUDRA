"""Exercise G02 export boundaries and untouched defaults on a short SDR fixture."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

import numpy as np
from shadow_luma import dev


def verify(cli, baseline, out):
    out.mkdir(parents=True, exist_ok=True)
    src = out/"cuts.mkv"
    levels = [20, 225, 22, 22, 225, 225, 225, 19, 20]
    yuv = np.full((len(levels), 270, 320), 128, np.uint8)
    yuv[:, :180] = np.array(levels, np.uint8)[:, None, None]
    subprocess.run(["ffmpeg", "-v", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "320x180",
                    "-r", "24", "-i", "-", "-c:v", "ffv1", "-colorspace", "bt709", "-color_range", "tv", src],
                   input=yuv.tobytes(), check=True)
    results = {}
    for fmt, transfer in [("ffv1rgb16", "smpte2084"), ("hdr10", "smpte2084"), ("hlg", "arib-std-b67")]:
        reference = None
        for mode in ("baseline", "default", "patch"):
            exe = baseline if mode == "baseline" else cli
            name = fmt+"-"+mode
            movie = out/(name+(".mkv" if fmt == "ffv1rgb16" else ".mp4"))
            cmd = [str(exe), "video", "-", str(src), "--output", str(movie), "--format", fmt,
                   "--grade", str(dev.b0.GRADE), "--input-transfer", "rec709", "--input-primaries", "rec709"]
            if mode == "patch":
                cmd += ["--shadow-filter", "patch"]
            dev.b0.run(cmd)
            meta = json.loads(Path(str(movie)+".json").read_text())
            info, = json.loads(subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", "v:0",
                "-count_frames", "-show_streams", "-of", "json", movie]))["streams"]
            if (info["color_transfer"] != transfer or info["color_primaries"] != "bt2020" or
                    int(info["nb_read_frames"]) != len(levels) or
                    [f["index"] for f in meta["frames"]] != list(range(len(levels))) or
                    meta.get("shadow_filter") != ("patch" if mode == "patch" else None) or
                    meta["scene_cuts"] != [0, 1, 2, 4, 7]):
                raise ValueError((name, info, meta["scene_cuts"]))
            if fmt != "ffv1rgb16" and (info["pix_fmt"],info["color_space"]) != ("yuv420p10le","bt2020nc"):
                raise ValueError(info)
            digest = hashlib.sha256(dev.decode_codes(movie,320,180).tobytes()).hexdigest()
            if mode == "baseline":
                reference = (digest, meta["frames"])
            if mode == "default" and (digest, meta["frames"]) != reference:
                raise ValueError("Default changed for "+fmt)
            results[name] = dict(decoded=digest, transfer=transfer, frames=len(levels), cuts=meta["scene_cuts"])
            print(name, digest, flush=True)
    refused = out/"unsupported.mp4"
    cmd[cmd.index("--output")+1] = str(refused)
    r = subprocess.run(cmd+["--input-range","full"], capture_output=True, env=dev.b0.cli_env())
    if r.returncode == 0 or refused.exists() or b"Shadow patch requires" not in r.stderr+r.stdout:
        raise ValueError((r.returncode,r.stdout,r.stderr))
    results["rejected_full_range"] = True
    results["cli_sha256"] = hashlib.sha256(cli.read_bytes()).hexdigest()
    results["baseline_sha256"] = hashlib.sha256(baseline.read_bytes()).hexdigest()
    (out/"smoke.json").write_text(json.dumps(results, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("cli", "baseline", "out"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    verify(args.cli.resolve(), args.baseline.resolve(), args.out.resolve())
