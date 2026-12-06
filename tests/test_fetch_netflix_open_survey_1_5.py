"""pipeline/fetch_netflix_open_1_5.py --survey (1.5 Step 19): folders summarised, one probe frame per new sequence."""
from __future__ import annotations

import io
import json
import urllib.parse

from pipeline import fetch_netflix_open_1_5 as f

BUCKET_KEYS = {
    "SolLevante/hdr10/SolLevante_HDR10.mov": 30_000_000_000,
    "SolLevante/sdr/SolLevante_SDR.mov": 20_000_000_000,
    **{f"CosmosLaundromat/exr/cosmos_{n:05d}.exr": 10_000_000 for n in range(30)},
    **{f"Chimera/tif5994/Chimera_5994_{n:05d}.tif": 5 for n in range(10)},     # under 24 frames: no probe
    **{f"Nocturne/x/n_{n:07d}.exr": 7 for n in range(5)},                       # not a probe root
}


class Resp(io.BytesIO):
    status = 200

    def __enter__(self):
        return self

    def __exit__(self, *a):
        return False


def opener(req, timeout=None):
    url = req if isinstance(req, str) else req.full_url
    q = urllib.parse.parse_qs(urllib.parse.urlparse(url).query)
    if "list-type" in q:
        prefix = q.get("prefix", [""])[0]
        items = "".join(f"<Contents><Key>{k}</Key><Size>{s}</Size></Contents>" for k, s in sorted(BUCKET_KEYS.items())
                        if k.startswith(prefix))
        return Resp(f'<ListBucketResult xmlns="http://s3.amazonaws.com/doc/2006-03-01/">{items}'
                    "<IsTruncated>false</IsTruncated></ListBucketResult>".encode())
    key = urllib.parse.unquote(urllib.parse.urlparse(url).path.lstrip("/"))
    key = key.split("/", 1)[1] if key.startswith("download.opencontent") else key
    return Resp(b"\0" * BUCKET_KEYS[key])


def test_the_survey_lists_every_folder_and_probes_only_new_sequences(tmp_path, monkeypatch):
    monkeypatch.setattr(f, "BUCKET", "https://example.invalid")
    out = tmp_path / "survey.json"
    res = f.survey(tmp_path / "dest", out, probe=True, opener=opener)
    folders = res["folders"]
    assert folders["SolLevante/hdr10"]["files"] == 1 and folders["SolLevante/hdr10"]["ext"] == {".mov": 1}
    assert folders["CosmosLaundromat/exr"]["files"] == 30
    assert folders["CosmosLaundromat/exr"]["first"] == "cosmos_00000.exr" and folders["CosmosLaundromat/exr"]["last"] == "cosmos_00029.exr"
    assert [p["key"] for p in res["probes"]] == ["CosmosLaundromat/exr/cosmos_00015.exr"]
    assert (tmp_path / "dest" / "_probe" / "survey" / "CosmosLaundromat/exr/cosmos_00015.exr").stat().st_size == 10_000_000
    assert json.loads(out.read_text())["folders"]["Nocturne/x"]["files"] == 5
    assert "CosmosLaundromat/exr/" in out.with_suffix(".txt").read_text()


def test_step19_titles_fetch_whole_movies_and_skip_frames_already_held(tmp_path, monkeypatch, capsys):
    held = tmp_path / "held"
    held.mkdir()
    (held / "Chimera_DCI4k2398p_HDR_P3PQ_00012.tif").write_bytes(b"x")
    keys = {"SolLevante/sdr/": 0, "SolLevante/sdr/SolLevante_SDR_UHD_24fps.mov": 16,
            **{f"Chimera/tif_DCI4k2398p/Chimera_DCI4k2398p_HDR_P3PQ_{n:05d}.tif": 5 for n in range(30)}}
    monkeypatch.setattr(f, "list_keys", lambda prefix, opener=None: [(k, s) for k, s in sorted(keys.items()) if k.startswith(prefix)])
    monkeypatch.setitem(f.TITLES["chimera2398"], "have", str(held))
    assert f.main(["--dest", str(tmp_path / "d"), "--titles", "sol_levante_sdr", "chimera2398", "--dry-run"]) == 0
    out = capsys.readouterr().out
    assert "sol_levante_sdr: 0 of 2 frames" in out and "0.0 GB" in out
    assert "chimera2398: 1 files already held" in out          # frame 12 is held; 0 and 24 are fetched
    assert "chimera2398: 3 of 30 frames (every 12th)" in out
    assert "step19" not in f.TITLES and set(f.STEP19) <= set(f.TITLES)
