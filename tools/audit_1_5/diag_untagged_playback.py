"""Why AppPlayback.AnUntaggedMovieIsDecodedInOrderAndStartsAtOnce differs on this machine (11 Dec 2026 audit).

Runs the two ffmpeg commands RUDRA uses for an untagged 10-bit movie, exactly as the app builds them:
  paused  media/src/sequence.cpp  sequence_frame_file: one frame to PNG (ffmpeg picks the PNG's pixel format)
  played  app/playback.cpp         MovieFeeder::start: frames in order as raw rgb48le
and reports which ffmpeg ran, the PNG's pixel format, both outputs' precision and the largest difference.
Needs only ffmpeg/ffprobe on PATH (the same ones the test finds) and numpy.

    python tools/audit_1_5/diag_untagged_playback.py
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

W, H, FPS, INDEX = 320, 192, 25, 10
# video_rgb_scale_options for this clip: no matrix tag, 192 lines -> bt601; no range tag, yuv420p10le -> limited
COLOUR = "in_color_matrix=bt601:in_range=limited:out_range=full"


def run(argv, **kw):
    r = subprocess.run(argv, capture_output=True, **kw)
    if r.returncode != 0:
        sys.exit(f"failed: {' '.join(argv)}\n{r.stderr.decode(errors='replace')}")
    return r


def precision(a16: np.ndarray) -> str:
    if np.all(a16 % 257 == 0):
        return "8-bit (every value a multiple of 257)"
    return "more than 8-bit"


def main() -> None:
    ffmpeg, ffprobe = shutil.which("ffmpeg"), shutil.which("ffprobe")
    if not ffmpeg or not ffprobe:
        sys.exit("ffmpeg/ffprobe not on PATH")
    print("ffmpeg :", ffmpeg)
    print("        ", run([ffmpeg, "-version"]).stdout.decode().splitlines()[0])
    tmp = Path(tempfile.mkdtemp(prefix="rudra-diag-untagged-"))
    clip = tmp / "untagged_clean.mkv"
    run([ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=s={W}x{H}:r={FPS}:d=2",
         "-pix_fmt", "yuv420p10le", "-c:v", "ffv1", str(clip)])

    # Paused path. sequence.cpp seeks a quarter frame before the frame's packet time; testsrc2 starts at 0.
    png = tmp / "paused.png"
    when = max(0.0, INDEX / FPS - 0.25 / FPS)
    run([ffmpeg, "-v", "error", "-y", "-accurate_seek", "-ss", f"{when:.6f}", "-i", str(clip),
         "-vf", "scale=" + COLOUR, "-frames:v", "1", str(png)])
    png_fmt = run([ffprobe, "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=pix_fmt",
                   "-of", "csv=p=0", str(png)]).stdout.decode().strip()
    # Read the PNG back as 16-bit without changing its values (an 8-bit PNG comes out as v * 257).
    paused = np.frombuffer(run([ffmpeg, "-v", "error", "-i", str(png), "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"])
                           .stdout, dtype="<u2").reshape(H, W, 3)

    # Played path, as MovieFeeder::start builds it at full size (max_side 0).
    played_all = np.frombuffer(run([ffmpeg, "-v", "error", "-nostdin", "-threads", "0", "-accurate_seek",
                                    "-ss", f"{INDEX / FPS:.6f}", "-i", str(clip), "-map", "0:v:0", "-frames:v", "1",
                                    "-vf", "scale=" + COLOUR, "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"])
                               .stdout, dtype="<u2")
    played = played_all.reshape(H, W, 3)

    d = np.abs(paused.astype(np.int32) - played.astype(np.int32))
    y, x, c = np.unravel_index(int(np.argmax(d)), d.shape)
    print("paused PNG pixel format :", png_fmt)
    print("paused precision        :", precision(paused))
    print("played precision        :", precision(played))
    print(f"largest difference      : {int(d.max())} / 65535 = {d.max() / 65535:.6f}"
          f"  (test allows {1 / 1023:.6f}) at x={x} y={y} channel={'RGB'[c]}"
          f"  paused={int(paused[y, x, c])} played={int(played[y, x, c])}")
    print("pixels differing        :", int(np.count_nonzero(d.max(axis=2))), "of", W * H)
    print("files kept in           :", tmp)


if __name__ == "__main__":
    main()
