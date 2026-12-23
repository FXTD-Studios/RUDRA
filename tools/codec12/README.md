# Experimental Windows 12-bit export

This is an opt-in backend for the native ACES v2 writer. The installed application, its menus, renderer and normal FFmpeg build stay unchanged. Use progressive video. ProRes XQ supports straight alpha when supplied on the first frame. DNxHR is colour-only. Save alpha separately for DNxHR.

| --log-format | Codec | Container | Encoder input |
| --- | --- | --- | --- |
| prores4444xq_12 | ProRes 4444 XQ | MOV | yuv444p12le or yuva444p12le |
| dnxhr_444_12 | DNxHR 444 | MXF OP1a | yuv444p12le |
| dnxhr_hqx_12 | DNxHR HQX | MXF OP1a | yuv422p12le |

The writer converts normalized floating-point codes directly to limited-range YCbCr. It uses BT.2020 coefficients for PQ and HLG and BT.709 coefficients for SDR and camera log. HQX averages horizontal chroma pairs before rounding. This bypasses a measured seven-code mid-gray offset in the prototype RGB48 scale path. The helper receives planar 12-bit samples and uses a full-precision forward transform. DNxHR codes DC differences in four-unit increments and quantizes AC from the 12-bit transform. The helper accepts only these profiles. The writer requests a strict pixel format, requires rudra-12 on PATH and records encoder input depth and probed output format in provenance.json.

## Rebuild and verify

Use Ubuntu with make, patch, MinGW-w64 x86-64 GCC (POSIX) and binutils. Obtain the [FFmpeg 8.1.2 release archive](https://ffmpeg.org/releases/ffmpeg-8.1.2.tar.xz). The build script checks its SHA-256, applies the patch to a fresh tree and retains that tree for inspection.

```bash
bash tools/codec12/build.sh /path/to/ffmpeg-8.1.2.tar.xz /path/to/rudra-12.exe
```

From the repo root in PowerShell, use a scratch directory for the generated test movies. These commands assume the RC1 audit build and helper are present. Use an unmodified ffmpeg and ffprobe on PATH and Python with NumPy.

```powershell
$root = (Get-Location).Path
$env:PATH = "$root/reports/rc1_app_audit/codec12;$env:PATH"
Push-Location (New-Item -ItemType Directory -Path "$root/reports/rc1_app_audit/codec12/check" -Force)
try {
    & "$root/.venv/Scripts/python.exe" "$root/tools/codec12/verify.py"
    if ($LASTEXITCODE) { throw "12-bit verification failed" }
} finally { Pop-Location }
```

Use the rebuilt build/rc1_app_audit/cli/Release/rudra-native.exe with the usual aces-v2 arguments and e.g. `--log pq1000 --log-format prores4444xq_12`. Keep the verified helper on the process PATH. The experimental helper is omitted from standard release packages.

## Acceptance evidence and limits

The Windows test decodes three 2048 × 512 frames per profile. All three reproduced 3,505 luma and 3,585 chroma codes per channel exactly on aligned constant tiles. The alternating black and white blocks also matched exactly. Mean absolute errors on the detailed sinusoidal frame were 0.74 codes for XQ, 1.85 for 444 and 3.71 for HQX. These are lossy codecs. Those numbers describe this synthetic pattern only. The native unit test separately checks every legal grayscale code and primary red under both matrices.

## Independent editor checks on 21 December 2026

The test set comprised three synthetic precision patterns, three 24-frame UHD clips and five single-frame exports from the native ACES writer covering LogC4, SDR, HLG and PQ.

- DaVinci Resolve 21.0.4.5 imported all 11 as 12-bit and exported a first-frame still for each. All three UHD clips were 3840 × 2160, 23.976 fps and 24 frames with start timecode 01:02:03:04.
- Adobe After Effects 26.5x89 imported the same 11 clips. Four sampleImage calls per clip returned pixel values in a 32-bpc project. This confirms decoding and geometry. It does not establish bit-exact Adobe color handling. After Effects treated the five single-frame exports as stills. Its command-line logs also contained importer probe and GPU warnings.
- Stock FFmpeg decoded the complete 24-frame clips. The precision test rechecked the complete legal range after the muxer corrections.

The original MXF display descriptor cropped 512 lines to 486 for both DNxHR profiles. The helper now preserves progressive DNxHR heights including the analogous 608-line case. Both editors confirmed 2048 × 512. The 608-line case has not been tested in an editor. DNxHR 444 previously carried a full-range RGB descriptor despite YCbCr samples. The helper writes a CDCI descriptor with explicit video levels. On the PQ 444 sample the mean absolute difference between a Resolve still and an FFmpeg decode, downsampled to 192 × 108 RGB8, fell from 5.62 to 1.00 codes. This is a diagnostic comparison only.

Local evidence lives in reports/rc1_app_audit/codec12/cdci under resolve-results.txt, resolve-uhd.txt, adobe-final.txt and uhd.txt. The five native exports are in reports/rc1_app_audit/priority1/codec12c. Audit helper SHA-256 was FB64E87A8AF7E0DF160DC2C323C3FD022B2FF6165AF191F7228D86AB75EB8271.

Media Composer was unavailable on this workstation. Neither an Avid decoder certification nor an Apple reference comparison has been performed. Premiere Pro was not included in the Adobe check.

## Internal Windows package and sustained verification

Use the learned ACES source with a movie or a folder of frames. Choose Movie, select 12-bit in the existing Bit depth row, then choose XQ, HQX or 444. Selecting 12-bit from an incompatible codec selects XQ. The three experimental batch presets use the same encoder. The helper must be discoverable on the process PATH. In a normal package the app adds its ffmpeg directory to PATH. A saved 12-bit selection with a missing helper should be refused at render time.

For internal builds only, add `-ExperimentalCodec12 <artifact-folder>` to the Windows packaging command. The artifact folder holds rudra-12.exe and ffmpeg-8.1.2.tar.xz. The staging script checks the verified binary, pristine archive, patch and build script hashes and includes the archive, license, patch, build instructions and tests alongside the helper. Rebuilds may have different binary hashes. Verify a rebuild before changing the pinned hash. Public-release mode rejects the experimental option.

The isolated RC1 package passed the model-free smoke test. With the local ONNX model and only the packaged executables, it produced six-frame movies in all three 12-bit profiles and in the original 10-bit XQ and HQX modes. Each decoded successfully and retained the supplied starting timecode. The model weights are separate from the test package.

Run `python tools/codec12/soak.py <path-to-rudra-12.exe>` with stock ffmpeg and ffprobe on PATH and at least 16 GiB of temporary storage. One temporary file is retained at a time. The generator supplies synthetic UHD motion using planar 12-bit input. The precision test above separately checks the low bits.

| Profile | Frames decoded | File size in bytes | Generation and encode time |
| --- | ---: | ---: | ---: |
| DNxHR 444 | 1,440 | 10,494,449,709 | 88.39 s |
| DNxHR HQX | 1,440 | 5,245,016,109 | 50.95 s |
| ProRes 4444 XQ | 1,440 | 2,775,838,428 | 86.62 s |

All three retained 3840 × 2160 at 24000/1001 fps, the requested profile, 12-bit pixel format and 01:02:03:04 start timecode. These timings include synthetic frame generation and piping while other builds ran. They exclude model inference. The one-minute checks do not establish feature-length performance. Local results are in reports/rc1_app_audit/codec12/soak.txt.

The Qt integration test used the packaged engine and local model. It rendered all three profiles through the Deliver controls and checked the missing-helper refusal in a separate process.

## ProRes XQ alpha verification

The revised helper SHA-256 is DB2D86E4CE20DB54ADDA7C3ED2B9F37965A717CD2CDDC1A6F8763D82E1AC528A. The earlier independent editor and sustained colour-only results above describe the preceding build. The only codec change since then is the additional XQ alpha input and its sample expansion.

The writer rounds straight alpha to 12 bits. The encoder repeats the top four bits to expand those samples into the 16-bit ProRes alpha field. Effective source precision is 12 bits. A missing alpha plane after an RGBA first frame becomes opaque. If the first frame was RGB and alpha appears later, the XQ 12-bit export stops with an error.

Stock FFmpeg recovered all 4,096 values exactly from both a synthetic test and a native ACES export from 16-bit PNGs. After Effects 26.5 reported alpha on the native MOV and sampled the three frames at approximately 0.6253, 0 and 1. Resolve 21.0.4.5 automatically selected Straight and identified 12-bit Apple ProRes 4444 XQ. Compositing the packaged three-frame export over a blue video track produced the expected ramp, blue background and opaque grey. See reports/rc1_app_audit/codec12/alpha/composite-full.txt. The synthetic test also covers partial edge blocks, random alpha and opaque runs.

Before release, validate against independent Apple and Avid decoders, confirm chroma siting, MXF interchange, timecode and rate control on long UHD material, and review redistribution, notices and corresponding-source packaging for this modified FFmpeg build. No certification or real-time performance claim is made.
