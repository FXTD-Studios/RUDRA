# RC1 Windows display verification

**Software checks passed. Physical HDR calibration remains unverified.**

## LG with Windows HDR enabled

Windows now reports PQ / BT.2020 on both displays. The LG TV SSCR2 reports 8 bits per color, 1,499 nits peak and 799 nits full frame. These are Windows signal and capability reports. An actual panel measurement is still required for calibration.

Use the optional **RUDRA-LG-HDR.cmd** beside the internal package directory and move the viewer to the LG. This sets `RUDRA_VIEW_API=vulkan` for that launch only. Normal RUDRA.exe startup retains Direct3D 12. No display settings or export formats changed.

On the LG, Direct3D 11 and 12 offered only SDR in Qt. A diagnostic trial requesting scRGB despite the missing support returned RGBA8 and clipped high values. That trial was discarded. The Vulkan viewer carried 10, 100, 203, 600 and 1,000 nits at their intended values, and 2,000 nits at 1,498.8 after the preview limit. The same Vulkan window returned to the PA279CRV limit of 417.7 nits when moved back.

The packaged 720p24 test verified Vulkan scRGB on the LG and standard Direct3D 12 scRGB on the PA279CRV. One early test was interrupted when the viewer became hidden. All four visible repeat passes delivered 95 advances with zero skips at 512 × 288 preview size, recovering 1280-pixel width on pause. Local evidence is in `reports/rc1_app_audit/display-final/lg-hdr`, including `recheck-vulkan` and `recheck-default`. For app diagnostics use `--view-screen 1` with `--view-check` after confirming the screen index.

## Earlier mixed HDR and SDR configuration

| Display | Active Windows output | Viewer result |
| --- | --- | --- |
| PA279CRV, primary | 10-bit PQ / BT.2020, HDR on | Automatic Direct3D 12, Direct3D 11 and Vulkan delivered scRGB. OpenGL used SDR. |
| LG TV SSCR2 | 8-bit gamma 2.2 / BT.709, HDR off | All tested backends used SDR. The 1,499-nit value in the display description does not indicate active HDR. |

## What changed

Before the fix, Vulkan accepted scRGB on the LG while Windows was sending SDR. The viewer test incorrectly passed using the advertised 1,499-nit peak. RUDRA now matches the actual Windows monitor handle, checks the active DXGI color space before selecting a format and refreshes the output when the window changes screens. The viewer diagnostic accepts a screen index and omits HDR patch readings on SDR. The lower-level probe rejects an HDR pass on the SDR desktop. No Windows setting, UI or renderer default changed.

## Measurements

On the PA279CRV, Windows reported 417.71 nits. The viewer read 10, 100 and 203 nits at those three input levels. The 600, 1,000 and 2,000-nit patches all read 417.5 nits after the viewer's peak limit. This is the expected preview clipping. A highlight difference above that peak cannot be evaluated directly here. Export mastering levels are independent of the viewer limit.

All six window moves between the two screens passed with automatic Direct3D 12, explicit Direct3D 11 and Vulkan. Each display also passed 24 SDR viewer comparisons. The refreshed internal package passed its smoke test. Its 720p24 clip played on scRGB at a 512 × 288 proxy size, with 95 advances and zero skips on both runs. Pause restored the 1280-pixel width.

Local evidence is under `reports/rc1_app_audit/display-final`. The original Vulkan false pass is in `check-vulkan-1.json`. Use `fixed` for the revised per-screen reports and `packaged-default` for the app playback run.

## Repeat the checks

Use a current Release build and the configured Qt platform plugins. Check the screen indices before running. The viewer card returns 2 for an SDR-only output. Confirm the JSON verdict is NO-HDR in that case.

```powershell
$probe = "build/rc1_app_audit/render/probe/Release"
& "$probe/rudra-hdr-probe.exe" --list-screens
& "$probe/rudra-viewer-check.exe" --api auto --card --screen 0 --report primary.json
& "$probe/rudra-viewer-check.exe" --api vulkan --card --from-screen 0 --screen 1 --report to-secondary.json
& "$probe/rudra-viewer-check.exe" --api vulkan --card --from-screen 1 --screen 0 --report to-primary.json
```

## Calibration boundary

Readback samples the graphics buffer before panel processing. The legacy Windows GDI profile query returned the generic sRGB profile on both displays. This does not establish the state of HDR calibration or a hardware LUT. No connected calibration instrument was identified. Panel luminance, black level, white point, PQ tracking and gamut accuracy still require independent measurements. For a 1,000-nit master, review the brighter steps on a verified HDR reference display capable of that range.
