"""Exercise optional analytic settings together on a single 8-bit movie."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np

OPTIONS = dict(protect_texture=True, protect_black=True, shoulder_sdr_chroma=True,
               clip_fill_large_max_ev=0.5, adaptive=True)


def pattern(path):
    # Limited-range YUV, dim field, faint lines, warm color and a clipped window.
    raw = np.full((12, 3, 192, 384), 128, np.uint8)
    y = raw[:, 0]
    y[:] = 80
    y[:4, :96, :192] = 17
    y[4:8, :96, :192] = 16
    y[8:, :96, :192] = 18
    y[:, 96:, :192] = 96 + np.arange(192)//2 % 2
    y[:, :96, 192:] = 182
    raw[:, 1, :96, 192:] = 101
    raw[:, 2, :96, 192:] = 158
    yy, xx = np.ogrid[96:192, 192:384]
    distance = np.maximum(np.abs(xx-288)-77, np.abs(yy-144)-31)
    y[:, 96:, 192:] = np.clip(235-7*distance, 80, 235)
    y[:, 112:176, 210:250] = (235 - np.arange(12) % 3)[:, None, None]
    subprocess.run(["ffmpeg", "-v", "error", "-f", "rawvideo", "-s", "384x192", "-r", "24",
                    "-pix_fmt", "yuv444p", "-i", "-", "-c:v", "libx264", "-qp", "0",
                    "-color_range", "tv", "-colorspace", "bt709", "-color_primaries", "bt709",
                    "-color_trc", "bt709", path], input=raw.tobytes(), check=True)


def render(cli, folder, label, options, peak):
    movie = folder / (label + ".mkv")
    grade = folder / (label + ".json")
    params = dict(analytic=True, source_curve="bt1886_shoulder", clean_skies=True, carry_chroma=True, **options)
    adaptive = params.pop("adaptive", False)
    grade.write_text(json.dumps(params))
    subprocess.run([cli, "video", "-", folder / "source.mkv", "--grade", grade, "--output", movie,
                    "--format", "ffv1rgb16", "--audio", "none", "--peak-nits", str(peak), "--input-transfer", "rec709",
                    "--input-primaries", "rec709", "--input-matrix", "bt709", "--input-range", "limited",
                    "--bright-hold", "adaptive" if adaptive else "off"], check=True, stdout=subprocess.DEVNULL)
    info = json.loads(Path(str(movie)+".json").read_text())
    for k in ("protect_texture", "protect_black"):
        if info.get(k, False) != options.get(k, False):
            raise ValueError((k, info))
    if (info.get("bright_hold") == "adaptive") != adaptive:
        raise ValueError(info)
    data = subprocess.check_output(["ffmpeg", "-v", "error", "-i", movie, "-pix_fmt", "rgb48le",
                                    "-f", "rawvideo", "-"])
    return np.frombuffer(data, "<u2").reshape(12, 192, 384, 3)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--peak", type=int, choices=(1000, 4000), default=4000)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        pattern(folder / "source.mkv")
        combo = render(args.cli, folder, "combined", OPTIONS, args.peak)
        results = {}
        for omit in [*OPTIONS, "all", "none"]:
            options = {} if omit == "all" else {k: v for k, v in OPTIONS.items() if k != omit}
            other = render(args.cli, folder, omit, options, args.peak)
            changed = np.any(other != combo, axis=-1)
            results[omit] = dict(changed=int(changed.sum()), black=int(other[4:8, 24:72, 24:168].max()),
                                 stripes=int(changed[:, 120:168, 24:168].sum()),
                                 warm=int(changed[:, 24:72, 216:360].sum()),
                                 window=int(changed[:, 120:168, 216:360].sum()))
            print(omit, results[omit], flush=True)
        args.output.write_text(json.dumps(results, indent=2))
        for flag, region in (("protect_texture", "stripes"), ("protect_black", "black"),
                             ("shoulder_sdr_chroma", "warm"), ("adaptive", "window"),
                             ("clip_fill_large_max_ev", "window")):
            if not results[flag][region]:
                raise AssertionError(f"{flag} had no measurable effect in {region}")
        if results["none"]["changed"] or results["none"]["black"]:
            raise AssertionError("Combined render differs on replay or lifts black")


if __name__ == "__main__":
    main()
