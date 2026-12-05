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
