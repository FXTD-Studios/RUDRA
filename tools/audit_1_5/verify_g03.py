"""Cross-check the registered G03 development exports without re-rendering them."""
from pathlib import Path
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.g03 import long_check


def stream(p):
    raw = subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", "v:0", "-count_packets",
                                   "-show_entries", "stream=nb_read_packets,width,height,color_transfer,color_range,color_space,color_primaries,profile,pix_fmt,level",
                                   "-of", "json", p])
    return json.loads(raw)["streams"][0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    rows = [json.loads(x) for x in (args.root / "g03_long_scores.jsonl").read_text().splitlines() if x.strip()]
    keys = {f"m{t}_{res}" for t in ("060", "330", "480") for res in ("hd", "uhd")}
    arms = {"hdr10", "hdr10_qp1", "hlg", "hlg_qp1"}
    if len(rows) != 24 or {(r["key"], r["arm"]) for r in rows} != {(k, a) for k in keys for a in arms}:
        raise ValueError("Incomplete or repeated G03 rows")
    sources = {k: stream(args.root / (k+".sdr.mkv")) for k in keys}

    def check(r):
        key, arm = r["key"], r["arm"]
        path = args.root / f"{key}.{arm}.mp4"
        src = sources[key]
        s = stream(path)
        frames = int(s["nb_read_packets"])
        level = s["level"]/30
        rate = long_check.bitrate(long_check.probe(path)["packets"])
        within = rate["peak_1s_mbps"] <= long_check.HIGH_TIER[level]
        if (rate["peak_1s_mbps"] != r["peak_1s_mbps"] or within != r["within_level"] or
                level != r["level"] or level > (5.2 if key.endswith("_uhd") else 4.1)):
            raise ValueError((path, rate, level))
        trc = "smpte2084" if arm.startswith("hdr10") else "arib-std-b67"
        tags = (s["color_transfer"], s["color_primaries"], s["color_space"], s["color_range"],
                s["profile"], s["pix_fmt"])
        if (frames != int(src["nb_read_packets"]) or frames != r["frames"] or
            path.stat().st_size != r["bytes"] or (s["width"], s["height"]) != (src["width"], src["height"]) or
            tags != (trc, "bt2020", "bt2020nc", "tv", "Main 10", "yuv420p10le")):
            raise ValueError((path, src, s))
        subprocess.run(["ffmpeg", "-v", "error", "-xerror", "-threads", "4", "-i", path,
                        "-map", "0:v:0", "-f", "null", "-"], check=True)
        return dict(key=key, arm=arm, frames=frames, decoded=True, p95=r["p95"], flicker=r["flicker"],
                    within_level=r["within_level"], peak_mbps=r["peak_1s_mbps"], level=s["level"]/30)

    with ThreadPoolExecutor(max_workers=3) as pool:
        checks = list(pool.map(check, rows))
    args.output.write_text(json.dumps(checks, indent=2))
    for arm in sorted(arms):
        group = [c for c in checks if c["arm"] == arm]
        print(arm, [c["frames"] for c in group], [c["p95"] for c in group],
              sum(c["flicker"] == "PASS" for c in group), sum(c["within_level"] for c in group))


if __name__ == "__main__":
    main()
