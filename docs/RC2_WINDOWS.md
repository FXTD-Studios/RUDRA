# RUDRA 1.5.0-rc.2 for Windows x64

**Internal candidate, 21 December 2026. Final release remains on hold.** The local branch is `codex/1.5-rc2`. Keep the [RC1 evidence](RC1_APP_AUDIT_2026-12-20.md) separate from the checks below.

## Build and package

Use a separate build directory with the Windows release dependencies and add `-C native/cmake/RC2.cmake` to the CMake configure command from the repository root. The numeric version stays 1.5.0. RC2 sets the prerelease label in its build cache. Use a fresh cache for final builds.

The Windows Release build includes the Qt desktop app, analytic CLI, OpenColorIO, OpenCV, ONNX Runtime, OFX and Adobe plug-ins. Staging used `scripts/PACKAGE_WINDOWS.ps1 -Isolated -PublicRelease -NoLibTorch -SkipBuild -BuildDirectory build/rc2 -NoArchive`. The local portable archive contains no model weights. The experimental 12-bit helper is excluded. The package was neither signed nor published.

Both Windows executables report `1.5.0-rc.2`, have the prerelease flag and match their build outputs. Startup, package weight check and CLI version passed. All 182 ZIP entries matched the staged files by SHA-256. The complete file manifest is in `build/rc2/package-hashes.json`.

| File | SHA-256 |
|---|---|
| RUDRA.exe | `285d3dcfa2f67b78178f97180a95a4a76320ddc9e00313b0bb2ed77fadcc8f87` |
| rudra-native.exe | `d78d54c346a3f73dfbfe62c251bd364039cb4d28d697c9ded39ca73ee7e0ee75` |
| RUDRA-1.5.0-rc.2-windows-x64.zip | `f8207c338b86da489571dc2ae00e16e495a3d4cc4faa4df43c978e767cb209fa` |

## Verification

The 53 targeted native video, HDR and shadow tests passed. The packaged CLI reproduced the RC1 development CLI's default decoded frames and per-frame reports on the nine-frame FFV1 RGB16, HDR10 and HLG cut fixture. The experimental shadow filter preserved cuts and tags and refused a full-range source. See `build/rc2/native-check.xml` and `build/rc2/rc2-smoke/smoke.json`.

All 39 targeted desktop tests passed together in the final run, including playback, movie delivery, workflow and reflection tracking. See `build/rc2/verified-rc2.xml`. Desktop tests use the Qt SDK offscreen platform plug-in and the staged runtime. The first combined run timed out while stepping through the movie after the first frame. The workflow subsequently passed four times in isolation and passed again in the combined run. The cause of the initial timeout remains unconfirmed. The reflection test now clears its own test settings before checking the initial state.

## Export and scopes review, 22 December 2026

The RC2 native Release executable passed 22 targeted tests across seven suites. These cover HDR10, viewer measurements, scope drawings, encoding, delivery scope values, float decode and headroom export. Local evidence is in `build/rc2/final-export-scopes.xml`.

### Export decisions

| Area | Verified | Remaining work |
| --- | --- | --- |
| Standard HDR10 and HLG | The short packaged cut test passed. Five of twelve earlier native reference deliveries exceeded 0.100 stop. | Run the selected shipping path on the full panel. |
| Experimental HEVC | [Twelve selected development exports](RC1_PICTURE_ACCEPTANCE.md) passed. Both dark HLG results reached exactly 0.100 stop. | Qualify profile selection on additional material. Measure long UHD rate, quality and throughput. Recheck the final package with audio, cuts, metadata and queue jobs. |
| 12-bit formats | [DPX supports 12-bit RGB](RC1_EXPORT_PRECISION.md). The standard Windows movie encoders accept up to 10-bit ProRes and DNxHR input. | Keep 12-bit XQ, HQX and 444 internal unless independent Apple and Avid decoding, MXF interchange, chroma siting, timecode, sustained UHD and [distribution review](../tools/codec12/README.md) are complete. |
| Shadow correction | The [completed diagnostic](RC1_SHADOW_STABILITY.md) passed 63 measurable comparisons across 21 clips. | Nine of 288 fitted PU21 comparisons lack midtone support in both arms. Preserve the missing results and the original hold. |

### GPU preview and scope processing

The RC2 GPU parity utility passed D3D11, D3D12, Vulkan and OpenGL on the RTX 4080 SUPER. Local logs and reports are in `build/rc2/final-{d3d11,d3d12,vulkan,gl}.{log,json}`. This verifies preview calculations. It provides no live scope performance measurement.

The [viewer statistics worker](../native/app/main_window.cpp) runs on the CPU. The [scope widgets](../native/app/scope_widgets.cpp) draw with Qt and compute the RGB parade and gamut counts from sampled pixels. The [ACES frame handler](../native/app/aces_master.cpp) invokes that parade calculation directly. These figures describe the viewed image. Use decoded delivery measurements for file QC.

### GPU scope development results

The local Windows development build adds optional GPU waveform, histogram and Rec.2020 vectorscope processing for analytic playback. Cached ACES playback also requests a PQ RGB parade and P3-D65 and Rec.2020 gamut counts. Enable with `RUDRA_GPU_SCOPES=1` and open Scopes. The shipped RC2 package and default scope settings are unchanged. The CPU continues to supply paused measurements and export QC.

The [compute pass](../native/render/src/scope_pass.hpp) samples the viewer model texture, with asynchronous readback of reduced data. Streaming results more than two frame indices behind are rejected. The age limit applies when accepting results and does not guarantee a fresh result every frame. The development build also reuses an in-flight decode when the playhead catches the worker, prepares high-rate analytic frames on the decoder thread and defers baseline RGB calculation during high-rate plain model playback until comparison is needed.

On the RTX 4080 SUPER, all 64 scope checks passed across D3D11, D3D12, Vulkan and OpenGL. Each backend ran eight synthetic fixtures twice. Run `rudra-viewer-check --api d3d12 --scopes` and repeat with `--no-parade` for the analytic path. The fixture checks include exact scope bins and vectorscope bytes. Parade mean and peak have a 0.002 nit tolerance. All 96 SDR viewer comparisons with `--defer-baseline` passed within one 8-bit code. The final targeted runs passed 38 native and 13 desktop tests. Local evidence is in `build/scope-dev` under `final-*-*.log`, `gold-*.json`, `scope-engine-final.xml` and `scope-final-tests.xml`.

#### Follow-up on 60 fps playback

**Keep real-time qualification on hold.** The [clip-fill Gaussian blur](../native/core/src/clip_fill.cpp) now processes adjacent samples together. It preserves the tap order, double accumulation and intermediate float rounding. A local MSVC Release comparison matched the original bytes on 180 combinations of size and sigma, including one-pixel dimensions. A [permanent regression test](../native/tests/test_clip_fill.cpp) compares the clamped edges with a scalar reference. The rebuilt app passed 73 native and 13 desktop tests. See `build/scope-dev/blur-engine-final.xml` and `blur-app-final.xml`.

The repeat UHD run reduced median analytic reconstruction time from 13.6 to 6.9 ms per delivered frame in the instrumented builds (trace7 and trace8). The first proxy draw took 49 to 74 ms in those runs. These measurements cover separate stages that overlap. They do not prove sustained real-time playback. A thread limit and a change to when the media clock starts did not reliably improve the first pass. Neither experiment nor temporary tracing is in the clean build.

Panel 7 used the same 96-frame sources as panel 6, GPU scopes enabled, D3D12 and a 512-pixel proxy. Local executable SHA-256 `07A14B8EEFA2839C59260EABADCB338B0987B4EE2094824077424CE2898FC073`. Each pass restored the paused viewer and completed the image captures. First advance and elapsed time include startup. Scope updates count accepted callbacks, which can be less frequent than picture advances.

| Source | Pass | Advances | Skipped | Scope updates | First advance (ms) | Elapsed (ms) |
|---|---:|---:|---:|---:|---:|---:|
| 1920x1080 | 1 | 90 | 5 | 70 | 318 | 1944 |
| 1920x1080 | 2 | 95 | 0 | 82 | 100 | 1711 |
| 3840x2160 | 1 | 73 | 22 | 24 | 459 | 2074 |
| 3840x2160 | 2 | 95 | 0 | 74 | 190 | 1793 |

Local reports are under `build/scope-dev/bench/panel7-*-60-gpu/`. The two repeat passes reached 95 advances each. First-pass drops and the gap between picture and scope updates remain open. The earlier same-build results below show why these short runs cannot establish sustained performance.

#### Same-build playback verification

**Hold real-time qualification.** Local panel 6 used a single Windows development executable, SHA-256 `ACF82FBD1E03664A6FDAE446AD90EBFF183BB9522707DFFCF0F6021D1C075284`, verified before and after the checks. The same route and clips were run with scopes hidden, CPU scopes visible and GPU scopes visible. Each pair is first pass / repeat, out of 95 possible advances on 96 synthetic H.264 frames. The final two columns give GPU updates and the maximum lag in source frames for accepted updates. The measured age does not include how long a previous plot remained visible. The viewer uses a proxy and the test counts callbacks, not physical scanout.

| Source | fps | Hidden advances | CPU advances | GPU advances | GPU updates | Max lag |
|---|---:|---:|---:|---:|---:|---:|
| 1920x1080 | 24 | 95 / 95 | 95 / 95 | 74 / 82 | 44 / 57 | 2 |
| 1920x1080 | 30 | 91 / 35 | 59 / 40 | 95 / 95 | 95 / 94 | 2 |
| 1920x1080 | 60 | 23 / 22 | 60 / 95 | 92 / 94 | 74 / 70 | 2 |
| 3840x2160 | 24 | 95 / 95 | 95 / 95 | 72 / 68 | 46 / 39 | 2 |
| 3840x2160 | 30 | 84 / 95 | 44 / 45 | 50 / 57 | 24 / 41 | 2 |
| 3840x2160 | 60 | 22 / 27 | 22 / 25 | 21 / 25 | 9 / 11 | 0 |

All 36 timing passes completed. Seventeen of 18 subsequent viewer checks captured the requested images. UHD 60 fps with GPU scopes reported “viewer or frame lost” after both timing passes. A fresh repeat captured successfully and again delivered 21 and 25 advances, with 7 and 10 GPU updates. The failure remains unexplained. The low counts across all three UHD 60 fps modes show a broader playback bottleneck. The large differences between modes and runs do not establish a reliable GPU speedup. Preserve all reports under `build/scope-dev/bench/panel6-*` and `repeat6-*`.

Reproduce with the same test clips and a fresh output directory for each run. Use `RUDRA.exe --view-check <report.json> --movie <clip.mp4> --out <directory> --frame 48 --playback-check --playback-benchmark`. Set `RUDRA_GPU_SCOPES=0` for `--scopes-closed` and the CPU `--scopes-open` run, then set it to 1 for the GPU `--scopes-open` run. Keep the viewer visible. Before promotion, profile the slow runs with per-stage timings, verify scope freshness across cuts, check device fallback and run cached ACES on production footage.

#### Earlier playback measurements

Each cell with two numbers shows first and repeat passes on a 96-frame synthetic H.264 clip. Each pass has 95 possible advances. The D3D12 desktop test counts analytic preview callbacks and accepted GPU updates. It uses a 512-pixel playback proxy and restores a 1600-pixel paused preview. These are source dimensions, not a full-resolution rendering or physical display cadence measurement.

| Source | fps | Hidden advances | CPU advances | GPU advances | Initial GPU updates | Revised GPU updates | Max accepted lag in frames |
|---|---:|---:|---:|---:|---:|---:|---:|
| 1920x1080 | 24 | 95 / 95 | 95 / 95 | 95 / 95 | 46 / 48 | 95 / 94 | 2 |
| 1920x1080 | 30 | 95 / 95 | 95 / 95 | 95 / 95 | 0 / 1 | 94 / 94 | 2 |
| 1920x1080 | 60 | 95 / 95 | 94 / 95 | 92 / 95 | 14 / 5 | 79 / 77 | 2 |
| 3840x2160 | 24 | 94 / 95 | 95 / 95 | 94 / 95 | 44 / 47 | 93 / 94 | 2 |
| 3840x2160 | 30 | 92 / 95 | 95 / 95 | 94 / 95 | 3 / 5 | 92 / 94 | 2 |
| 3840x2160 | 60 | 84 / 95 | 84 / 95 | 82 / 94 | 6 / 3 | 49 / 75 | 2 |

The initial single-readback version missed nearly every 30 fps update. Three readback slots now allow successive frames in flight. The initial version measured waveform and histogram only. Revised analytic runs also include the vectorscope. The 24 and 30 fps controls used panel 1, the revised GPU path used panel 3 and the 60 fps comparison used panel 4 for all three modes. Reports are in `build/scope-dev/bench/panel*-*/report.json`. These are short development runs across iterations. The same-build comparison above supersedes these figures for release decisions.

The 60 fps GPU passes missed 3 and 0 advances in HD and 13 and 1 in UHD. The first UHD pass also missed 11 advances with scopes hidden. A four-frame pre-roll added 52 to 71 ms before first delivery and still dropped frames, so it was removed. Keep the GPU path opt-in pending sustained high-rate testing, actual cached ACES playback on production material, and verification of seeks, shot changes and device fallback. The synthetic parade checks do not establish performance in a real ACES session.

### Final release

The latest experimental work is outside the staged RC2 package. Keep calibrated HDR display review and the [application release checks](RC1_APP_AUDIT_2026-12-20.md) open until evidence exists for the final revision.
