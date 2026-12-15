"""Exercise native CLI unknown-colour handling with a synthetic untagged source."""
import argparse
import hashlib
import json
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory

from tools.b0.run import cli_env, GRADE, REPO


def verify(cli, folder):
    ffmpeg = REPO / "build/native_gate_b/app/Release/ffmpeg/ffmpeg.exe"
    src = folder / "untagged.avi"
    subprocess.run([str(ffmpeg), "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=128x72:rate=24",
                    "-frames:v", "4", "-c:v", "rawvideo", "-pix_fmt", "yuv420p", "-color_range", "unknown",
                    "-color_primaries", "unknown", "-colorspace", "unknown", "-color_trc", "unknown",
                    str(src)], check=True, timeout=30)
    tags = ("color_range", "color_space", "color_primaries", "color_transfer")
    probe = json.loads(subprocess.check_output([str(ffmpeg.with_name("ffprobe.exe")), "-v", "error",
                       "-show_entries", "stream=pix_fmt," + ",".join(tags), "-of", "json", str(src)], timeout=30))
    stream, = probe["streams"]
    if stream.get("pix_fmt") != "yuv420p" or any(stream.get(k) not in (None, "unknown") for k in tags):
        raise ValueError(f"Unexpected input identity: {stream}")
    fields = dict(transfer="rec709", primaries="rec709", matrix="bt709", range="limited")
    rows = []
    for omitted in ("all", *fields, "none"):
        dst = folder / f"{omitted}.mkv"
        report = Path(str(dst)+".json")
        args = [str(cli), "video", "-", str(src), "--format", "ffv1rgb16", "--output", str(dst),
                "--grade", str(GRADE), "--dynamic-metadata", "off"]
        for k, value in fields.items():
            if omitted not in ("all", k):
                args.extend(["--input-" + k, value])
        r = subprocess.run(args, capture_output=True, text=True, env=cli_env(), timeout=60)
        if omitted == "none":
            ok = (r.returncode == 0 and dst.exists() and report.exists() and
                  json.loads(report.read_text())["input_contract"] == fields)
        else:
            flag = "--input-" + ("transfer" if omitted == "all" else omitted)
            ok = r.returncode != 0 and flag in r.stderr and not dst.exists() and not report.exists()
        rows.append({"omitted": omitted, "exit": r.returncode, "pass": ok, "diagnostic": r.stderr.strip()[:220]})
    return {"cli_sha256": hashlib.sha256(cli.read_bytes()).hexdigest(), "probe": stream, "checks": rows,
            "verdict": "PASS" if all(r["pass"] for r in rows) else "FAIL"}


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("cli", type=Path)
    p.add_argument("out", type=Path)
    a = p.parse_args()
    with TemporaryDirectory(dir=REPO / "tmp") as tmp:
        result = verify(a.cli.resolve(), Path(tmp))
    with a.out.open("x") as f:
        json.dump(result, f, indent=2)
    raise SystemExit(0 if result["verdict"] == "PASS" else 1)
