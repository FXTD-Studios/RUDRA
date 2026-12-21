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

## Open checks

The [shadow panel](RC1_SHADOW_STABILITY.md) uses the original development CLI to preserve comparability. Phase B stopped at comparison 33 when Approaching Storm lacked the PU21 fit in both arms at all three rates. All three pairs of decoded masters were byte-identical. Amendment 24 continues diagnostics while preserving the original failure and missing scores. These comparisons cannot qualify RC2.

The [delivery tests](RC1_PICTURE_ACCEPTANCE.md) still exceed the 0.10-stop limit on five of twelve reference exports. RC2 keeps the existing renderer and encoder defaults. The short cut fixture cannot establish long-excerpt flicker performance.
