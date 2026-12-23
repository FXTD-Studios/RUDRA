# Licence texts that travel with the packages

Every RUDRA package carries a `licenses` folder (1.5, checklist row 64) beside `LICENSE` and `NOTICE`. NOTICE names
each third-party component and holds the MIT, BSD-3-Clause and zlib texts; this folder holds the longer texts the
components ask to travel with them.

From this folder, in every package:

- Apache-2.0.txt for OpenCV and OFL.txt and OFL-Geist.txt for the embedded fonts.

- `LGPL-3.0.txt` and `GPL-3.0.txt`: Qt 6.8.3 is licensed under the LGPL version 3, which is a set of additional
  permissions on the GPL version 3, so both texts go with it.
- `ICU-73-LICENSE.txt`: ICU 73.2, which comes with Qt in the Linux package's `lib/` (from ICU's release-73-2 tag).

Added by the packaging scripts from the dependencies themselves:

- Windows (`scripts/PACKAGE_WINDOWS.ps1`): `onnxruntime-ThirdPartyNotices.txt` (ONNX Runtime's NuGet package),
  `DirectML-LICENSE.txt` and `DirectML-ThirdPartyNotices.txt` (DirectML's NuGet package), and `opencv/` (the
  prebuilt OpenCV's `etc/licenses`, for what `opencv_world` bundles).
- macOS and Linux (`scripts/package_mac.sh`, `scripts/package_linux.sh`): `onnxruntime-ThirdPartyNotices.txt`
  (the ONNX Runtime release archive).
- Linux (`scripts/package_linux.sh`): `system-libraries.txt`, each library `lib/` takes from the build system with
  its package, version and licence, and `system/<package>/`, that package's licence files.

The record of what ships and why: `docs/THIRD_PARTY_LICENSES.md`.
