"""ACEScg luminance and scanline EXR input for the settle study."""

from pathlib import Path

import numpy as np

LUMA = np.array([0.2722287168, 0.6740817658, 0.0536895174], dtype=np.float32)


def read_exr(path: Path) -> tuple[np.ndarray, dict[str, np.ndarray]]:
    import OpenEXR

    with OpenEXR.File(str(path), separate_channels=True) as exr:
        if len(exr.parts) != 1 or exr.header()["type"] != OpenEXR.scanlineimage:
            raise ValueError(f"{path}: expected a single scanline EXR image")
        channels = exr.channels()
        if not all(c in channels for c in "RGB"):
            raise ValueError(f"{path}: expected R, G and B channels")
        rgb = np.stack([channels[c].pixels for c in "RGB"], axis=-1).astype(np.float32)
        generated = channels.get("rudra.generated")
        return rgb, {} if generated is None else {"rudra.generated": generated.pixels.copy()}
