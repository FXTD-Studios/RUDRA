"""training/export_for_hub.py: a reused export folder loses models no longer listed (30 Nov 2026)."""
import importlib.util
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("export_for_hub", REPO / "training" / "export_for_hub.py")
efh = importlib.util.module_from_spec(spec)
spec.loader.exec_module(efh)


def test_a_withdrawn_model_left_from_an_earlier_export_is_removed(tmp_path):
    folder = tmp_path / "sdr2hdr"
    folder.mkdir()
    for name in ("sdr2hdr_image_v8.safetensors", "sdr2hdr_image_v8.config.json",
                 "sdr2hdr_shadow_v1.safetensors", "sdr2hdr_shadow_v1.config.json",
                 "index.json", "SHA256SUMS"):
        (folder / name).write_text("x")
    removed = efh.remove_unlisted(folder)
    assert removed == ["sdr2hdr_image_v8.config.json", "sdr2hdr_image_v8.safetensors"]
    assert sorted(p.name for p in folder.iterdir()) == [
        "SHA256SUMS", "index.json", "sdr2hdr_shadow_v1.config.json", "sdr2hdr_shadow_v1.safetensors"]


def test_v8_is_not_listed():
    assert "sdr2hdr_image_v8" not in {name for name, _ in efh.MODELS}
