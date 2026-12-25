# Third-party components and licences (release record)

The record for RUDRA 1.5.0 and 1.5.1, on Windows, macOS and Linux, written 8 Dec 2026 from the packaging scripts
(`scripts/PACKAGE_WINDOWS.ps1`, `scripts/package_mac.sh`, `scripts/package_linux.sh`, `scripts/native_app.sh`),
`native/cmake/RudraDeps.cmake`, `native/ofx/CMakeLists.txt` and the licence files of the pinned dependencies in
`tmp/native_deps`. It replaces the draft of 25 Oct 2026, which covered Windows only. The notices users receive are in
`NOTICE`, which every package carries. This is a working record, not legal advice.

## What the packages carry

Every package copies `LICENSE`, `NOTICE` and a `licenses` folder (`docs/licenses/README.md`: the LGPL-3.0 and GPL-3.0
texts for Qt, ONNX Runtime's ThirdPartyNotices, and on Windows DirectML's licence and notices and OpenCV's
`etc/licenses`); the packages also carry ffmpeg with its `LICENSE.txt` and `SOURCE.txt`. No package carries model weights: every model is a download in the app that shows its licence first.

| Component | Version | Where | How it ships | Licence | In NOTICE |
|---|---|---|---|---|---|
| Qt | 6.8.3 | all | dynamic libraries beside the app (windeployqt, macdeployqt, `lib/` on Linux) | LGPL-3.0, Qt's third-party parts under their own | yes: relinking, where the source is |
| OpenColorIO | 2.5.2 (pinned by SHA-256) | all | DLL / dylib / `.so`, with yaml-cpp, Expat, Imath, pystring, minizip-ng and zlib built into it | BSD-3-Clause; MIT, MIT, BSD-3, BSD-3, zlib, zlib | yes, with each holder |
| OpenColorIO-Config-ACES (`cg-config-v4.0.0_aces-v2.0_ocio-v2.5`) | built into OCIO 2.5.2 | all | inside OpenColorIO | BSD-3-Clause | yes |
| ONNX Runtime | 1.24.4 | all (DirectML build on Windows, Core ML on macOS, CPU on Linux) | DLL / dylib / `.so` | MIT, with its ThirdPartyNotices | yes, points at its ThirdPartyNotices |
| DirectML | 1.15.4 (the ORT 1.24.4 package's dependency) | Windows | `DirectML.dll` | Microsoft Software License Terms (DirectML): redistributable in an application, Windows only | yes |
| OpenCV | 4.14.0 (pinned by SHA-256 on Windows) | all | Windows: the prebuilt `opencv_world` DLL; macOS, Linux: core, imgproc, imgcodecs built from source, static | Apache-2.0; its bundled parts under their own (below) | yes |
| OpenEXR, Imath, libdeflate | 3.3.2, 3.1, as OpenEXR fetches it | all | static (`RUDRA_OPENEXR_FETCH`) | BSD-3-Clause, BSD-3-Clause, MIT | yes |
| zlib | 1.3.1 (pinned by SHA-256) | where the system has none | static | zlib | yes |
| nlohmann/json | 3.11.3 (pinned by SHA-256) | all | header-only | MIT | yes |
| OpenFX SDK | OFX_Release_1.5.1 | the OFX plug-in | compiled into `RUDRA.ofx` | BSD-3-Clause | yes |
| MSVC runtime | Visual Studio's redistributable folder | Windows | DLLs beside the app | Visual Studio redistributable terms | yes |
| FFmpeg, FFprobe | 8.1.2 gyan.dev "full" (pinned by SHA-256) | Windows | separate programs, never linked | GPL-3.0 | yes (as before) |
| FFmpeg, FFprobe | 8.1.2-5 Jellyfin portable GPL (pinned by SHA-256) | macOS | separate programs, never linked | GPL-3.0 | yes |
| FFmpeg, FFprobe | 8.1.2 BtbN GPL, n8.1.2-50-g1a748fe2cd (pinned by SHA-256; no libfdk-aac) | Linux | separate programs, never linked | GPL-3.0 | yes |
| ICU | 73.2 (with Qt) | Linux | `lib/libicu*` | Unicode License (ICU) | yes: `licenses/ICU-73-LICENSE.txt` |
| Linux system libraries the package brings | as on AlmaLinux 8 | Linux | `lib/` | MIT (xcb-util, libxcb parts, xkbcommon-x11), libpng, LGPL-2.1+ (GnuTLS, libtasn1), LGPL-3.0+ or GPL-2.0+ (Nettle, GMP, libidn2, libunistring), BSD-3-Clause (p11-kit), OpenSSL / SSLeay (libcrypto 1.1) | yes: NOTICE, and `licenses/system-libraries.txt` with each package's licence files, written by `package_linux.sh` |

Not shipped: LibTorch and CUDA (only a `-WithAcesEngine` Windows build carries them; `release.yml` does not pass it),
GoogleTest (tests only), Python and its packages (AI fill's setup installs them on the user's computer).

OpenCV's Windows `opencv_world` includes libjpeg-turbo, libpng, libtiff, OpenJPEG, OpenEXR 2 and Imath, zlib,
protobuf, FlatBuffers, ittnotify, SoftFloat and Intel IPP ICV; their texts are in `opencv\build\etc\licenses` of the
OpenCV 4.14.0 Windows release. The macOS and Linux build (`scripts/native_app.sh`) has only zlib, libpng,
libjpeg-turbo, libtiff and libwebp in it (`-DBUILD_LIST=core,imgproc,imgcodecs`, OpenEXR, OpenJPEG and FFmpeg off).

RUDRA's code is AGPL-3.0-only from 16 Dec 2026. The non-free libraries above (DirectML, Intel IPP ICV inside
`opencv_world`, the MSVC runtime) and CUDA in `-WithAcesEngine` builds are covered by the additional permission under
AGPL section 7 in `NOTICE`, so the packages can be passed on under the AGPL.

## Downloaded by RUDRA, not in the packages

| What | From | Licence |
|---|---|---|
| RUDRA ACES 2, RUDRA AI fill v5 | huggingface.co/fxtdstudios/rudra-models (`dist/hf/models_1_5.json`) | AGPL-3.0-only from 16 Dec 2026, as the model repository says; copies obtained before under Apache 2.0 keep it |
| Wan2.1-VACE-1.3B (AI fill's base model) | `Wan-AI/Wan2.1-VACE-1.3B-diffusers` (`rudra/genfill/setup.py`) | Apache-2.0 |
| Florence-2-base (Suggest a prompt) | `florence-community/Florence-2-base` | MIT |
| AI fill's Python, PyTorch (CUDA 12.8 build) and packages | `scripts/genfill_bootstrap.ps1` / `.sh`, `scripts/genfill_constraints.txt` | each its own |

## Codecs and formats

- **FFV1 in MKV** and **OpenEXR** outputs carry no licence obligations.
- **HEVC (x265) and ProRes (prores_ks)** come from the bundled GPL ffmpeg, run as a separate program. HEVC encoding
  may carry patent-pool obligations for commercial distribution, separate from copyright: open item 5.

## Model weights

- RUDRA ACES 2 and RUDRA AI fill v5 are AGPL-3.0-only from 16 Dec 2026 (files: `dist/hf/models_1_5.json`, Hugging
  Face revision 6fd8893, published under Apache 2.0 before that date). The NOTICE's non-commercial statement covers only the withdrawn Beta 2 weights
  (`sdr2hdr_*`), which no package carries (`package_mac.sh` and `package_linux.sh` refuse them; a public Windows
  package carries no weights).
- The ACES v2 data audit of 25 Oct 2026 stands as recorded then: 351 fine-tune rows, all CC0 with
  `commercial_ok = true`; 527 sampler-v2 rows with every content-hash check passing
  (`G:/rudra_training/aces_context_sampler_v2_6000_20261024/declared_data_receipt_audit_527_20261024.json`). The
  initialisation's exact replay is still not available (`G:/rudra_training/provenance_guarded_projected600_20261025/README.md`).
- The 1.5 experiments used Netflix Open Content (CC BY 4.0) and *Tears of Steel* (CC BY 3.0) to train and score; no
  model in 1.5 was trained on either. Both are credited in NOTICE and the release notes.
- Outputs are marked as reconstructions (`rudra.reconstructed`, `rudra.generated`, provenance "not camera RAW").

## Open items before the tag (for Ahmed)

1. **Licence texts beside the binaries.** Done 8 Dec in the three packaging scripts: every package has a `licenses`
   folder (`docs/licenses/README.md`) with what NOTICE does not hold. Each script stops if a file it should copy is
   missing. Not yet run: the release run (row 41) is the first package built with it; look in the package's
   `licenses` folder then. `tmp\ROWS_59_60_PY_1_5.cmd` parses `PACKAGE_WINDOWS.ps1`.
2. **Qt LGPL.** Qt is linked dynamically and its libraries can be replaced (met). NOTICE says where Qt's source is,
   and the LGPL-3.0 and GPL-3.0 texts are in `licenses` (item 1).
3. **Linux `lib/`.** Done 9 Dec. RUDRA 1.3.3's released Linux package (same packaging script, build image and
   dependency versions as 1.5) has, besides Qt, ONNX Runtime and OpenColorIO: ICU 73.2 (with Qt), xcb-util and
   six of its parts, seven libxcb parts, libxkbcommon-x11, libpng16, and GnuTLS with what it needs (Nettle, GMP,
   libtasn1, libidn2, libunistring, p11-kit) and OpenSSL 1.1's libcrypto, which come in as dependencies of system
   libraries the build links. NOTICE now names them and their licences; `package_linux.sh` writes
   `licenses/system-libraries.txt` (each library's package, version and licence from rpm) and copies each
   package's licence files to `licenses/system/<package>/`; ICU's licence is `licenses/ICU-73-LICENSE.txt`. Check
   in the release run's package (row 41) that `system-libraries.txt` lists every file in `lib/`.
4. **DirectML's data clause.** Decided 9 Dec: PRIVACY.md names it. DirectML.dll imports no network API, only
   Windows' event tracing (EventRegister, EventWriteTransfer), and registers the TraceLogging providers
   Microsoft.Windows.AI.MachineLearning.Dml(.Diagnostics) with telemetry tags: Windows may send those events to
   Microsoft under its diagnostic data setting. ONNX Runtime's Windows builds do the same by default; RUDRA now
   turns that off (`Ort::Env::DisableTelemetryEvents`, `native/infer/src/onnxruntime_backend.cpp`).
5. **HEVC patents** for commercial use of HDR10 exports: a decision for counsel, as before.
6. **Signing** stays last: 1.5 is released unsigned while SignPath's approval is awaited (decided 7 Dec).
