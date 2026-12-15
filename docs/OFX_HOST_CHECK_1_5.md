# OFX host verification for RUDRA 1.5

Record the OS, host version, package version, SHA-256 of the loaded plug-in, engine build, GPU, driver, colour management, test clip, frame rate and output hash for every run. Do not certify a different package based on the installed binary. Use a new test project. Keep existing sessions and the system plug-in unchanged.

## Windows development evidence

65 native OFX checks passed, including 10 SDK HostSupport tests on an isolated Windows build. This build used the cached SDK, no OpenCV and no OpenEXR library. Release packaging and real hosts remain unverified. The installed plug-in differed from the existing release folder. The first Nuke 17.1v2 terminal attempt timed out. Its retry reported a permission error in licensing before the test could finish. No host acceptance recorded.

## Nuke terminal and interactive checks

Use a licensed test session with a single verified candidate on the OFX search path. Set RUDRA_OFX_CHECK_DIR to a new folder, then invoke Nuke in terminal mode with [nuke_smoke.py](../tools/ofx/nuke_smoke.py). Require samples.json with finite values, exact repeat and reopen, exposure response, source alpha and mask inversion. The script only runs in a fresh empty terminal session. Confirm the module path separately. The script alone does not establish identity.

In a new script read a tagged SDR chart as Raw. Compare linear Rec.2020, linear ACEScg and PQ Rec.2020 to a matching RUDRA render using the same source transform and settings. Verify black, 203-nit white, highlights and saturated patches. Check RGB and alpha independently. Connect a split alpha mask, invert and disconnect it. Confirm inactive pixels match bypass and selected pixels match the full effect. Exercise ROI, random access, cancelled render and project reopen. Repeat on the supported learned route with matching engine and model.

## Resolve

Use a new unmanaged DaVinci YRGB project with Rec.709 Gamma 2.4 timeline and no extra transforms. Verify both RUDRA effects appear. Test the dedicated Mask variant with black and white RGB halves and opaque alpha. Verify the selected half, inversion and removal. Repeat with an animated mask across a cut. Check the original effect with the node key. Verify that the host and effect do not both apply an output transform. Check repeated frames after scrubbing and reopening. Export a small high-precision sequence for independent comparison.

## Decision

Record pass, fail or unavailable for each item. Compare stable repeated output byte for byte on the same route. Register tolerances for different host formats before measuring. Block release on unresolved crashes, mask leakage, transformed bypass, missing effects, frame-order dependence or unverified required host coverage. Preserve failure evidence with the tested binary digest.
