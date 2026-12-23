# RUDRA 1.5 RC1 Windows application audit

20 December 2026 · Local Release build from `dd72d34f` plus the workspace changes · **Release held**

The automatic H.264 grade now matches across export routes. The learned preview returns to the correct grade after a restart and Undo. Windows application tests ran with the viewer, OpenCV, OpenColorIO and the local CPU ONNX model available. These results cover application behaviour. Picture acceptance, training, the frozen benchmark and renderer tuning remain paused.

## 1. Delivery and Queue

The [Reflection window tracking guide](RC1_REFLECTION_TRACKING.md) covers the subsequent application update and its verification scope.

A four-frame H.264 fixture had primaries, matrix and range but lacked a transfer tag. Both paths received the same explicit Rec.709 transfer and the same BT.1886 shoulder grade. The old automatic path produced different decoded hashes. They matched the two explicit settings below. The corrected Queue uses the existing direct-video codec inference when a saved job omits `lossy_source`. Explicit false still wins. Still-image and renderer defaults are unchanged.

| Saved setting | Direct MaxCLL / MaxFALL in nits | Queue MaxCLL / MaxFALL in nits | Decoded RGB48 SHA-256 prefix |
|---|---:|---:|---|
| Omitted | 912 / 249 | 912 / 249 | `77346471803a6670` |
| True | 912 / 249 | 912 / 249 | `77346471803a6670` |
| False | 700 / 244 | 700 / 244 | `f2781d692fd99e78` |

- The Python queue matched all three direct outputs too. The desktop test saved an H.264 job without the field, reopened it in another window, changed the live Hold steady switch and compared both decoded outputs. The saved switch stayed off.
- All 16 combinations of input field, explicit value or omission, and direct or native Queue path passed. Without an override the CLI refuses incomplete colour information. The app offers missing SDR values with Cancel selected. Known values stay intact. The delivery summary shows the effective curve, transfer and full-shot scope. Analytic movie-to-movie jobs with a partial range are blocked before rendering.
- The folder fallback test requested HLG and confirmed the existing PQ behaviour. Cancel left no job. Yes queued PQ without changing the HLG preference. Explicit sheet formats and Queue presets retain their own encoding. Changing a preset clears a previous sheet override.
- Output tests covered collisions, cancellation, the GPU wait, a failed engine, resuming, and missing final queue state handling. FFmpeg 8 frame metadata is carried through the output filter. QC also checks conflicting HEVC frame tags. The controlled before/after decoded hash was identical.
- The Python parser accepts the native-only lossless and log formats for graded jobs. The native video command validates against the same delivery profiles used by the encoder. Ungraded Python jobs retain the original profiles.
- All [18 format checks](../reports/rc1_app_audit/queue-formats/results.json) agreed across direct export, native Queue and Python Queue. They cover FFV1, uncompressed RGB16 MOV and both ACEScct and LogC4 in ProRes 422 HQ and 4444. The packaged Python client also successfully verified and skipped all three completed native jobs.

## 2. Desktop and cache

**Follow-up.** The [real-time playback fix](RC1_PLAYBACK_2026-12-20.md) sustained 720p24 and 1080p30 on the Windows review clips with a temporary analytic proxy. The original viewer checks below predate the fix.

- **332 passed, one skipped** in the full Windows Qt run. The remaining `CleanCompression` case passed separately with a local 02V SDR segment encoded to H.264 at CRF 28. The 11 Python stand-in cases ran on Windows, including the engine-exit and Stop paths. The colour-view test constructed the viewer.
- **736 native and 105 conform tests passed.** One disabled timing test stayed disabled. All 36 targeted CTest checks passed, including the canonical QA report and release version. All 30 required local evidence replays passed.
- **262 focused Python tests passed** with the rebuilt CLI and exact QA goldens enabled. This set covers delivery, colour, release packaging, machine contracts, queue replay and negative viewer checks.
- **Six disk cache tests passed.** The real engine generated a 144 × 96 ramp preview and a second grade with a reconstruction region. A second process restored both frames from disk, then undid the grade. Each restored image was compared across all RGB samples with its own cold reference. Maximum error had to stay below 0.1% of the corresponding peak. The initial test exposed a stale region marker on a disk hit. Updating that marker on every foreground request fixed the failed Undo.
- The viewer diagnostic rejects substituted media, missing or skipped Fit, loss of the window, a proxy or wrong frame, and failed captures. It verifies 12 successful frame deliveries, pause, last-to-first seek, a full-screen step, window restoration and three frame-48 captures from the 96-frame review plate. The [final upgraded copy](../reports/rc1_app_audit/install-4130c0e2039c47009d392d4f9e741951/viewer/viewer.json) showed 12 frames in 8.30 seconds with zero skips. Playback used the no-drop setting and an SDR swapchain. Real-time speed and calibrated HDR remain unverified.
- No layout, artwork, logo, theme, renderer default or grading algorithm was changed. Confirmation uses the standard dialog and the existing summary. Automatic cleaning is suppressed for the pinned playback diagnostic only.

## 3. Windows package and timing

The package uses the local 64-bit Release toolchain, Qt 6.8.3, FFmpeg 8.1.2, OpenColorIO and ONNX Runtime with DirectML and CPU support. It contains the Adobe and OFX plug-ins, with no model weights or LibTorch. The package and installer are unsigned local test artifacts. The app rendered HDR TV, HLG and ACES presets with only Windows system directories on PATH.

The isolated Inno rehearsal checks ZIP and installer checksums, compares every ZIP member and installed file with staging, and tests clean copy, removal, 1.3.2 upgrade, startup, viewer, rollback and cleanup. It uses the product's file-copy and obsolete-model rules with a unique test identity, no registry entries and no shortcuts. It preserves a sentinel user file. This does not cover the production setup wizard, associations, existing user settings or 1.3.3 project migration.

The timing run repeated the existing 24-frame Artist Workshop development EXR sequence twice per export at 24 fps. The four runs at each size used the existing QP4 test choice with QA off, on, on, off. Timing includes delivery and report writing. The independent decoded comparison follows timing. The app suite and packaging overlapped parts of these runs. The CLI was relinked afterwards to accept the four already supported log profiles. The HDR10 encoder stayed unchanged.

| Size | Median QA off | Median QA on | Overhead | Peak sampled process tree RSS | MaxCLL / MaxFALL in nits |
|---|---:|---:|---:|---:|---:|
| HD | 41.23 s | 42.18 s | 2.31% | 1.36 GB | 997 / 67 |
| UHD | 159.94 s | 175.19 s | 9.53% | 4.61 GB | 1000 / 67 |

All four files per resolution were byte-identical. The four requested reports matched the movie hashes. They returned REVIEW with incomplete picture coverage. The measured overhead was below 10% at both resolutions. The [HD](../reports/rc1_app_audit/timing/HD/result.json) and [UHD](../reports/rc1_app_audit/timing/UHD/result.json) samples cover two seconds of repeated material, with only two timings per condition.

## 4. Reproduction and evidence

Audit logs and intermediate files are local under [reports/rc1_app_audit](../reports/rc1_app_audit/). The build is under `build/rc1_app_audit`. Use fresh report directories. Set `RUDRA_NATIVE_VIDEO` and `RUDRA_NATIVE_QA` to the Release CLI, put matching dependencies and FFmpeg on PATH, and set `RUDRA_TEST_PYTHON` to the Python interpreter. The real cache test needs `RUDRA_TEST_ACES_PACKAGE` pointing at the local model directory. The optional compression test takes `RUDRA_HARD_CLIP`.

| Check | Reproduce from the repository root |
|---|---|
| Desktop | `build/rc1_app_audit/app/Release/rudra_app_tests.exe` |
| Legacy grade | `python -m tools.h0.check_grade_parity <work> <report.json>` |
| Colour metadata | `python -m tools.h0.check_partial_colour <work> <report.json>` |
| Lossless and log profiles | `python -m tools.audit_1_5.queue_formats <work>` |
| Live viewer | `python tools/audit_1_5/windows_viewer.py <app.exe> <tests.exe> <RUDRA-QA-96.mp4> <work>` |
| Timing | `python -m tools.audit_1_5.windows_timing tmp/validation_1217/delivery <work>` |
| Staging from this build | `scripts/PACKAGE_WINDOWS.ps1 -Isolated -PublicRelease -NoLibTorch -SkipBuild -BuildDirectory build/rc1_app_audit` |
| Isolated install | `python tools/audit_1_5/windows_install.py <previous-folder> <current-folder> --viewer <tests.exe> <RUDRA-QA-96.mp4>` |

## Local candidate

The [final isolated rehearsal](../reports/rc1_app_audit/install-4130c0e2039c47009d392d4f9e741951/result.json) passed all eight stages, including removal after rollback. All 182 files matched. The [six targeted desktop tests](../reports/rc1_app_audit/app-package-final.xml) also passed with the packaged CLI and runtime. Use `python -B` when inspecting the staged Python modules so imports leave no extra cache files in the staging tree.

The [unsigned ZIP](../dist/rehearsal/d15becee016b47fcb59104751bf12a37/RUDRA-1.5.0-windows-x64.zip) and [unsigned setup](../dist/rehearsal/d15becee016b47fcb59104751bf12a37/RUDRA-1.5.0-windows-x64-setup.exe) are internal test builds. The staged app, CLI and Python delivery files matched the workspace build and sources. The SHA-256 checksums below identify the exact artifacts.

| Artifact | SHA-256 |
|---|---|
| RUDRA.exe | `491b16600164bfb6cffa6eb4b807bca9dd34f0316f97089bd5335e7c61757134` |
| rudra-native.exe | `70152d964a8845a0ce9322d5ebf2d40c9b702646c3e349b8c3f6c8535d82acad` |
| ZIP | `0601cb8edf3d4b36859405a6eeda27501491cdd38b3fe26bf85300dd1151a3cf` |
| Setup | `e0c90417b55744a011ad8a57eb1e920a52906aded20d900c75bbd3f719618fda` |

The [grade results](../reports/rc1_app_audit/grade-candidate.json), [partial colour results](../reports/rc1_app_audit/colour-candidate.json), [app test XML](../reports/rc1_app_audit/app-release.xml), [separate clip test](../reports/rc1_app_audit/app-02V.xml), [Python XML](../reports/rc1_app_audit/python-final.xml) and [preset report](../reports/rc1_app_audit/presets-final/presets.json) are local evidence. The packaged desktop uses the Windows platform plugin. The separate offscreen test binary also needs the Qt SDK test plugin directory.

## Remaining release checks

Keep release on hold until the exact revision has three-platform CI, clean-machine installation and integration evidence, a 1.3.3 project upgrade, licensed host checks and sustained quiet-system performance testing. The isolated rehearsal used the available 1.3.2 package. The prior scope decisions for G07 and G14 remain in [the RC1 handoff](RC1_STATUS_2026-12-19.md). No publication or push was performed.
