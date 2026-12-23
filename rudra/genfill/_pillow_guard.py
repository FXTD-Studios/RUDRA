"""Temporary isolation for CVE-2026-137940 in the app's Python child processes."""

import sys


def block_imagemath():
    # Python honours a None entry even for imports initiated by Pillow plugins.
    # Never unload a native module already in use or change a host application's
    # interpreter when it imports rudra as a library.
    for name in ("PIL.ImageMath", "PIL._imagingmath"):
        if sys.modules.get(name) is not None:
            raise RuntimeError(f"{name} loaded before model process isolation")
        sys.modules[name] = None
