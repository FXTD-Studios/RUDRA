"""Measure native sequence delivery from linear Rec.2020 EXR to RGB16 PQ, HDR10, HLG and ProRes."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np
import OpenEXR
from temporal_quality import luminance_table

Y = np.array([.2627, .6780, .0593])
COLORS = np.array([[1,1,1], [1,0,0], [0,1,0], [0,0,1], [1,1,0], [0,1,1], [1,0,1], [1,.7,.4]], float)


def reference(rgb, peak):
    rgb = np.maximum(rgb, 0)
    y = rgb @ Y
    knee = .75 * peak
    compressed = np.where(y <= knee, y, peak - .25*peak*np.exp(-(y-knee)/(.25*peak)))
    scaled = rgb * (compressed / np.maximum(y, 1e-12))[..., None]
    maximum = scaled.max(axis=-1)
    fraction = np.ones_like(y)
    np.divide(peak-compressed, maximum-compressed, out=fraction, where=maximum > peak)
    return compressed[..., None] + fraction[..., None]*(scaled-compressed[..., None])


def deliver(cli, root, src, peak, target="ffv1rgb16", extra=()):
    proc = subprocess.run([cli, "deliver", src, "--output", root / f"out-{target}-{peak}",
                           "--target", target, "--peak-nits", str(peak), "--strict-colour",
                           "--source-space", "rec2020", "--nits-scale", "203", "--fps", "24", *extra],
                          stdout=subprocess.PIPE, text=True, check=True)
    info = json.loads(proc.stdout)
    movie = Path(info["file"])
    stream = json.loads(subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", "v:0",
                  "-show_entries", "stream=profile,pix_fmt,color_space,color_transfer,color_primaries,color_range",
                  "-of", "json", movie]))["streams"][0]
    return movie, info, stream


def decode(movie, shape):
    data = subprocess.check_output(["ffmpeg", "-v", "error", "-i", movie, "-pix_fmt", "rgb48le", "-f", "rawvideo", "-"])
    return luminance_table()[np.frombuffer(data, "<u2").reshape(shape)]


def chart():
    vals = np.unique(np.r_[np.linspace(0, 10000, 2048), .01, .1, 1, 10, 100, 203, 750, 1000, 1500, 2000, 3000, 4000])
    return (COLORS[:, None, :] * vals[None, :, None]).repeat(16, axis=0)


def write_exr(path, rgb):
    OpenEXR.File({}, {"RGB": np.ascontiguousarray(rgb / 203, dtype=np.float32)}).write(str(path))


def check(cli, root, src, rgb, peak, ramp):
    movie, info, stream = deliver(cli, root, src, peak)
    expected = reference(rgb, peak)
    actual = decode(movie, rgb.shape)
    if not (stream["color_primaries"] == "bt2020" and stream["color_transfer"] == "smpte2084"
            and stream["color_space"] == "gbr" and stream["pix_fmt"] == "gbrp16le"):
        raise ValueError(stream)
    error = abs(actual @ Y - expected @ Y)
    row = dict(peak=peak, stream=stream, maxcll=info["maxcll"], maxfall=info["maxfall"],
               max_channel=float(actual.max()), max_y_error=float(error.max()),
               mean_y_error=float(error.mean()), max_rgb_error=float(abs(actual-expected).max()))
    if ramp:
        y = actual[::16] @ Y
        row["drops"] = np.maximum(0, -np.diff(y, axis=1).min(axis=1)).tolist()
        row["white203"] = float(y[0, np.argmin(abs(rgb[0,:,0]-203))])
    return row


def hevc(cli, root, src, target, expected):
    movie, info, stream = deliver(cli, root, src, 1000, target)
    trc = "smpte2084" if target == "hdr10" else "arib-std-b67"
    if stream["profile"] != "Main 10":
        raise AssertionError(stream)
    if (stream["color_space"], stream["color_primaries"], stream["color_transfer"],
        stream["pix_fmt"], stream["color_range"]) != ("bt2020nc", "bt2020", trc, "yuv420p10le", "tv"):
        raise ValueError(stream)
    frame = json.loads(subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", "v:0",
                       "-show_frames", "-read_intervals", "%+#1", "-of", "json", movie]))["frames"][0]
    side = {i["side_data_type"]: i for i in frame.get("side_data_list", [])}
    if target == "hdr10":
        from fractions import Fraction
        tags = side["Content light level metadata"]
        if tags["max_content"] != info["maxcll"] or tags["max_average"] != info["maxfall"]:
            raise AssertionError((tags, info))
        if Fraction(side["Mastering display metadata"]["max_luminance"]) != 1000:
            raise AssertionError(side)
    elif "Content light level metadata" in side or "Mastering display metadata" in side:
        raise AssertionError("Unexpected HDR10 metadata on HLG")
    raw = subprocess.check_output(["ffmpeg", "-v", "error", "-i", movie, "-frames:v", "1",
                                   "-pix_fmt", "yuv420p10le", "-f", "rawvideo", "-"])
    luma = np.frombuffer(raw, "<u2")[:640*360].reshape(360, 640)
    centers = luma[32, 32::64].astype(float)
    v = (centers-64)/876
    if target == "hlg":
        a = 0.17883277
        b = 1-4*a
        c = .5-a*np.log(4*a)
        scene = np.where(v <= .5, v*v/3, (np.exp((v-c)/a)+b)/12)
        y = 1000*scene**1.2
        light = (expected/1000)**(1/1.2)
        signal = np.sqrt(3*light)
        high = light > 1/12
        signal[high] = a*np.log(12*light[high]-b)+c
    else:
        m1, m2 = 2610/16384, 2523/32
        c1, c2, c3 = 3424/4096, 2413/128, 2392/128
        p = np.maximum(v, 0)**(1/m2)
        y = 10000*(np.maximum(p-c1, 0)/(c2-c3*p))**(1/m1)
        light = (expected/10000)**m1
        signal = ((c1+c2*light)/(1+c3*light))**m2
    codes = np.rint(64+876*signal)
    if np.max(abs(centers-codes)) > 1:
        raise AssertionError((target, centers, codes))
    return dict(stream=stream, reference_codes=codes.tolist(), metadata=side, luma_codes=centers.tolist(), neutral_nits=y.tolist(),
                maxcll=info["maxcll"], maxfall=info["maxfall"])


def real_frames(cli, root):
    from skin_quality import sd
    items = json.loads(Path("configs/compare_set_step10.json").read_text())["items"]
    src = root / "real"
    src.mkdir()
    # A neutral strip on the first frame allows a direct 10-bit transfer check.
    levels = np.array([0., .1, 1, 10, 100, 203, 500, 750, 1000, 4000])
    image = np.broadcast_to(levels.repeat(64)[None, :, None], (360, 640, 3))
    frames = [image]
    for name in ("0001353", "0000310", "0001365", "0001317", "0001431", "0000238"):
        item, = [i for i in items if i["kind"] == "meridian" and i["asset_id"].startswith(name + "_")]
        _, rgb = sd.read_frame(item["sdr_path"], item["hdr_path"], "2020", 640)
        frames.append(rgb)
    for i, rgb in enumerate(frames):
        write_exr(src / f"test.{i:06d}.exr", rgb)
    lossless = root / "lossless"
    lossless.mkdir()
    out, info, stream = deliver(cli, lossless, src, 1000)
    pixels = decode(out, (len(frames), 360, 640, 3))
    expected = np.stack([reference(f.astype(float), 1000) for f in frames])
    max_rgb = expected.max(axis=-1)
    cll = int(np.ceil(max_rgb.max()))
    fall = int(np.ceil(max_rgb.mean(axis=(1,2)).max()))
    if (info["maxcll"], info["maxfall"]) != (cll, fall):
        raise AssertionError((cll, fall, info))
    err = abs((pixels[1:] - expected[1:]) @ Y)
    results = dict(real_y_max=float(err.max()), real_y_mean=float(err.mean()),
                   real_peak=float(pixels[1:].max()), maxcll=cll, maxfall=fall)
    if err.max() > .15:
        raise AssertionError(results)
    for target in ("hdr10", "hlg"):
        test = hevc(cli, root, src, target, expected[0, 32, 32::64, 0])
        test["sample_error"] = (np.array(test["neutral_nits"])-expected[0, 32, 32::64, 0]).tolist()
        print(target, test["luma_codes"], np.round(test["sample_error"], 2))
        if test["maxcll"] != cll or test["maxfall"] != fall:
            raise AssertionError(test)
        results[target] = test
    for target, profile, fmt in (("prores4444", "4444", "yuv444p12le"), ("prores422hq", "HQ", "yuv422p10le")):
        movie, _, stream = deliver(cli, root, src, 1000, target)
        if (stream["profile"], stream["pix_fmt"], stream["color_range"], stream["color_transfer"],
            stream["color_primaries"], stream["color_space"]) != (profile, fmt, "tv", "smpte2084", "bt2020", "bt2020nc"):
            raise AssertionError(stream)
        raw = subprocess.check_output(["ffmpeg", "-v", "error", "-i", movie, "-frames:v", "1",
                                       "-pix_fmt", fmt, "-f", "rawvideo", "-"])
        # The 4444 decoder expands the encoder's 10-bit input to 12 bits.
        y = np.frombuffer(raw, "<u2")[:640*360].reshape(360, 640)
        codes = y[32, 32::64] / (4 if fmt == "yuv444p12le" else 1)
        delta = abs(codes - results["hdr10"]["reference_codes"])
        results[target] = dict(stream=stream, luma_codes_10bit=codes.tolist(), max_error=float(delta.max()))
        print(target, "max code error", delta.max())
        if delta.max() > 1:
            raise AssertionError(results[target])
    return results


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("cli", type=Path)
    p.add_argument("folder", type=Path)
    p.add_argument("--diagnose", action="store_true")
    args = p.parse_args()
    args.folder.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        src = root / "frames"
        src.mkdir()
        rgb = chart()
        write_exr(src / "chart.000001.exr", rgb)
        rows = [check(args.cli, root, src, rgb, peak, True) for peak in (1000, 2000, 4000)]
        if not args.diagnose:
            result = real_frames(args.cli, root)
            (args.folder / "delivery.json").write_text(json.dumps(result, indent=2, allow_nan=False))
            print(result["real_y_max"], result["real_y_mean"], result["maxcll"], result["maxfall"])
    for r in rows:
        print(r["peak"], "max Y error", round(r["max_y_error"], 4), "largest drops", np.round(r["drops"], 3))
    (args.folder / "chart.json").write_text(json.dumps(rows, indent=2, allow_nan=False))
    if not args.diagnose and any(max(r["drops"]) > .001 or r["max_rgb_error"] > r["peak"]*.0001 for r in rows):
        raise AssertionError("Peak fit differs from expected shoulder")


if __name__ == "__main__":
    main()
