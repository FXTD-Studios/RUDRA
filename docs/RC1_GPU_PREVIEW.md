# RC1 adaptive GPU preview

The internal Windows package supports an opt-in **Rec.709** adaptive preview during steady-shot playback. It uses the same gain limit, near-white chroma history and motion release as the native adaptive video exporter. The viewer's default mode, interface and export choices remain unchanged.

To try it, close the test viewer and run these commands in PowerShell from the internal package directory. The variable is scoped to that shell and its child processes. Start RUDRA normally in a fresh shell to return to default playback.

```powershell
$env:RUDRA_VIEW_HOLD = "adaptive709"
.\RUDRA.exe
```

Use a Rec.709 transfer and Rec.709 primaries with steady shots enabled. The switch explicitly selects this source interpretation. It does not detect the input transfer. Use `--bright-hold adaptive` separately for native video export. Paused stills and routes that bypass the live composite hold do not use this history. The switch adds four RGBA32F textures only during adaptive hold, approximately 9 MiB at 512 × 288 or 506 MiB at UHD.

## GPU against the native hold calculation

On the RTX 4080 SUPER, each graphics API processed eight synthetic 64 × 48 frames. The probe supplies the same SDR and reconstructed HDR inputs to the shader and the native exporter's ShadowSmoother. Cases include single-channel noise, motion, near-white threshold crossings, changing inferred color, flashes, crushed blacks and zero luminance. Every channel met the existing absolute plus relative tolerance of 1e-6 + 0.0002 × |reference| in network units.

| Backend | Frames passed | Maximum absolute error | Maximum relative error |
| --- | ---: | ---: | ---: |
| Direct3D 11 | 8/8 | 1.55e-6 | 7.11e-6 |
| Direct3D 12 | 8/8 | 1.13e-6 | 3.51e-6 |
| Vulkan | 8/8 | 1.55e-6 | 7.41e-6 |
| OpenGL | 8/8 | 1.55e-6 | 7.41e-6 |

For each backend the existing 32 composite, 42 view, 80 HDR, four reduction and 16 prior hold measurements matched the pre-change reports exactly. Run `rudra-gpu-parity.exe --api d3d11 --report d3d11.json` and repeat with d3d12, vulkan and gl. Local evidence is in `reports/rc1_app_audit/gpu-before` and `reports/rc1_app_audit/gpu-final`.

## Desktop playback

The internal package passed its smoke test. The 96-frame 720p24 test used a 512 × 288 analytic preview and recovered 1280-pixel width on pause. The viewer log confirmed adaptive history reads. Each packaged run delivered 95 advances without skips. Active callback rates were 24.02 and 23.99 per second with adaptive, 24.01 and 24.00 by default. One earlier unpackaged default pass skipped one frame. See the packaged-adaptive709 and packaged-default folders under gpu-final.

The arithmetic comparison covers just the hold stage. Playback can use a smaller proxy, skip source frames or process different upstream data. The playback check measures callback cadence on an SDR swapchain. It cannot establish full-resolution export equivalence, physical display cadence or calibrated HDR appearance.
