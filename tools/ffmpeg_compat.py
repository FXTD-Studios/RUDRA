"""FFmpeg command line options shared by the video prep tools."""

import subprocess
from functools import lru_cache


@lru_cache(maxsize=None)
def passthrough_args(ffmpeg: str) -> tuple[str, str]:
    """Use -fps_mode where supported; FFmpeg 4.x uses -vsync 0, which FFmpeg 9 removed."""
    help_text = subprocess.run([ffmpeg, "-hide_banner", "-h", "full"],
                               capture_output=True, text=True, errors="replace").stdout
    return ("-fps_mode", "passthrough") if "-fps_mode" in help_text else ("-vsync", "0")
