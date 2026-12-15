"""1.3.2 (28 Nov 2026): an AI-filled frame keeps its master's EXR compression, whichever OpenEXR one Deliver chose."""
import numpy as np
import pytest

OpenEXR = pytest.importorskip("OpenEXR")

from rudra.genfill import run


@pytest.mark.parametrize("name", ["NO_COMPRESSION", "ZIP_COMPRESSION", "ZIPS_COMPRESSION", "PIZ_COMPRESSION",
                                  "DWAA_COMPRESSION", "B44_COMPRESSION"])
def test_the_filled_frame_keeps_its_masters_compression(tmp_path, name):
    comp = getattr(OpenEXR, name)
    h, w = 8, 12
    rgb = {c: np.full((h, w), v, np.float16) for c, v in zip("RGB", (0.5, 0.25, 2.0))}
    master = tmp_path / "f.000000.exr"
    OpenEXR.File({"compression": comp, "type": OpenEXR.scanlineimage}, rgb).write(str(master))
    fr = run.read_frame(master)
    alpha = np.zeros((h, w), np.float32)
    alpha[2:4, 3:6] = 1.0
    out = tmp_path / "out.exr"
    run.write_frame(out, fr, np.ones((h, w, 3), np.float32), alpha, {"rudra:test": "1"})
    with OpenEXR.File(str(out)) as f:
        assert f.header()["compression"] == comp
        assert "rudra.generated" in f.channels()


def _master(path, ap0: bool):
    h, w = 8, 12
    rgb = {c: np.full((h, w), v, np.float32) for c, v in zip("RGB", (0.5, 0.25, 2.0))}
    hdr = {"compression": OpenEXR.ZIP_COMPRESSION, "type": OpenEXR.scanlineimage}
    if ap0:
        hdr["chromaticities"] = (0.7347, 0.2653, 0.0, 1.0, 0.0001, -0.077, 0.32168, 0.33767)
    OpenEXR.File(hdr, rgb).write(str(path))
    alpha = np.zeros((h, w), np.float32)
    alpha[2:4, 3:6] = 1.0
    return alpha


def test_an_aces_2065_1_fill_stays_rgb_only_with_its_channels_in_mask(tmp_path):
    """1.5: ST 2065-4 is RGB only; the mask and the fill's channels go to mask/<frame>.exr, and read_frame reads them."""
    master = tmp_path / "m.000001.exr"
    alpha = _master(master, ap0=True)
    fr = run.read_frame(master)
    assert fr["gamut"] == "ap0"
    out = tmp_path / "out" / "m.000001.exr"
    out.parent.mkdir()
    run.write_frame(out, fr, np.ones(alpha.shape + (3,), np.float32), alpha, {"rudra:test": "1"}, keep_master_layer=True)
    with OpenEXR.File(str(out), separate_channels=True) as f:
        assert sorted(f.channels()) == ["B", "G", "R"]
    with OpenEXR.File(str(run.mask_file(out)), separate_channels=True) as f:
        ch = f.channels()
        assert "rudra.generated" in ch and "rudra.reconstructed" in ch
        assert np.array_equal(np.array(ch["R"].pixels), np.array(ch["rudra.reconstructed"].pixels))
    back = run.read_frame(out)
    assert back["channels"]["rudra.generated"][2, 3] == 1.0 and back["channels"]["rudra.generated"][0, 0] == 0.0


def test_an_acescg_fill_can_keep_the_picture_before_it_as_a_layer(tmp_path):
    master = tmp_path / "m.000001.exr"
    alpha = _master(master, ap0=False)
    fr = run.read_frame(master)
    for keep in (False, True):
        out = tmp_path / f"out_{keep}.exr"
        run.write_frame(out, fr, np.ones(alpha.shape + (3,), np.float32), alpha, {}, keep_master_layer=keep)
        with OpenEXR.File(str(out), separate_channels=True) as f:
            ch = f.channels()
            assert ("master.R" in ch) == keep
            assert "rudra.generated" in ch
            if keep:
                assert np.array(ch["master.R"].pixels)[2, 3] == 0.5 and np.array(ch["R"].pixels)[2, 3] == 1.0
        assert not run.mask_file(out).exists()
