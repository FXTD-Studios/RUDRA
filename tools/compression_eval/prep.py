"""Reference + degraded clips for the compression clean test: 48 frames (1 s in) of each master as a lossless 10-bit
FFV1 reference, and web encodes of it: x264 CRF 28, x265 CRF 30 (the shadow-clean doc's), x264 CRF 20 (a good one)."""
import subprocess, sys, os
# usage: prep.py [--video DIR] [CLIP ...]   (DIR: the folder of 10-bit masters, D:\video on the PC)
args = sys.argv[1:]
V = "D:/video"
if args[:1] == ["--video"]:
    V, args = args[1], args[2:]
clips = args or ["01V", "02V", "04V", "07V", "09V", "fire", "03V", "Porch"]
ENC = {
    "x264_crf28": ["-c:v", "libx264", "-preset", "medium", "-crf", "28", "-pix_fmt", "yuv420p"],
    "x265_crf30": ["-c:v", "libx265", "-preset", "medium", "-crf", "30", "-pix_fmt", "yuv420p", "-x265-params", "log-level=error"],
    "x264_crf20": ["-c:v", "libx264", "-preset", "medium", "-crf", "20", "-pix_fmt", "yuv420p"],
}
os.makedirs("clips", exist_ok=True)
for c in clips:
    ref = f"clips/{c}_ref.mkv"
    if not os.path.exists(ref):
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-ss", "1", "-i", f"{V}/{c}.mp4", "-frames:v", "48", "-c:v", "ffv1",
                        "-level", "3", "-pix_fmt", "yuv420p10le", ref], check=True)
    for name, args in ENC.items():
        out = f"clips/{c}_{name}.mp4"
        if not os.path.exists(out):
            subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", ref] + args + ["-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", out], check=True)
    print(c, flush=True)
