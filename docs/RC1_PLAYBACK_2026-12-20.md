# RC1 Windows playback verification

20 December 2026 · **Real-time analytic preview verified on two Windows clips** · [Application audit](RC1_APP_AUDIT_2026-12-20.md)

The local Release build delivered every expected advance after frame zero with zero reported skips on four passes. The 1080p30 file is a scaled, frame-rate-converted H.264 derivative of the 720p24 review clip. It tests throughput with the same content.

| Clip and pass | Advances | Active callbacks/s | First callback | Play to stop | Additional pause wait |
|---|---:|---:|---:|---:|---:|
| [720p24](../reports/rc1_app_audit/playback/clock24/report.json) first | 95/95 | 24.03 | 298 ms | 4.273 s | 736 ms |
| 720p24 repeat | 95/95 | 24.02 | 85 ms | 4.073 s | 735 ms |
| [1080p30](../reports/rc1_app_audit/playback/clock30/report.json) first | 119/119 | 29.95 | 294 ms | 4.272 s | 1190 ms |
| 1080p30 repeat | 119/119 | 30.02 | 106 ms | 4.109 s | 1188 ms |

Active cadence uses the intervals between the first and last observed callbacks. Startup and final refinement are separate. The test measures viewer delivery. It cannot establish physical scanout or unique frame content.

Profiling identified full preview analytic clip fill as a major cost. During real-time playback with a nonzero playback size, the sequential movie feeder now limits preview pixels to a 512 px long edge. The app computes analytic clip-fill fields at up to 160 px and resizes them to the preview. The status bar identifies the proxy. Fine detail can look softer until pause. Pausing restored the original preview widths of 1280 and 1600 px respectively. Full-size playback, every-frame processing and exports retain their original reconstruction. Variable-rate inputs, learned models, longer shots and higher rates have no new real-time guarantee.

The clock starts on first delivery and corrects for timer rounding. Skip accounting stops at the range boundary. Sequence resets invalidate in-flight inference before it can repopulate the paused cache. All [11 playback and timeline tests](../reports/rc1_app_audit/app-clock.log) and [seven frame-engine tests](../reports/rc1_app_audit/frame-engine.log) passed.

The [unsigned Windows package](../reports/rc1_app_audit/playback/package-play/report.json) repeated 720p24 at 24.03 and 24.02 callbacks/s with 95 advances and zero skips each time. The first callbacks arrived at 387 and 83 ms. Pause refinement took 734 and 720 ms. The executable matched the tested build, both archive and installer checksums verified, and all 182 ZIP members matched staging. The installer was built separately and left uninstalled.

## Before the fix

| Mode | Process and pass | Elapsed | Delivered callbacks | Callbacks/s | Additional wait for paused last frame |
|---|---|---:|---:|---:|---:|
| Default | A, first | 4.271 s | 3 | 0.70 | 1.142 s |
| Default | A, repeat | 5.052 s | 6 | 1.19 | 0 s |
| Every frame | B, first | 55.251 s | 96 | 1.74 | 0 s |
| Every frame | B, repeat | 54.843 s | 96 | 1.75 | 0 s |
| Default | C, first | 10.048 s | 2 | 0.20 | 6.140 s |
| Default | C, repeat | 4.405 s | 3 | 0.68 | 0 s |

Each pass began with frame zero already displayed and loop off. Timing includes starting playback and stopping at the end. The app counts successful deliveries to the viewer, which can include a repeated frame. The count is not a measurement of distinct physical display refreshes. The 96 callbacks in every-frame mode include one more than the 95 advances available after frame zero. No unique-frame or exact drop count is claimed.

The default skip counter reported 96 to 236 skips on a 96-frame clip. In `MainWindow::play_tick`, the counter adds the difference to the clock's due frame before checking the end of the range. A late tick can count frames beyond the end. This makes the displayed skip count unreliable. The delivery rates and elapsed times independently fail the real-time check.

All three runs settled on the last frame and passed the three frame-48 SDR swapchain capture checks. The [unaltered package control](../reports/rc1_app_audit/playback/control/report.json) delivered 12 frames in 23.36 seconds with skipping disabled. The prior control took 8.30 seconds. Both failed the speed target. The variability limits comparisons between runs.

## Baseline scope and reproduction

- Windows x64 Release, Intel Core i9-14900KF, RTX 4080 SUPER installed. Adapter selection and display scanout were not independently measured. The clip SHA-256 is `aa5cff9fe69f9d3f7d48ef0d329341971fca0f3a9e0ee565e9b85fbe638444c1`.
- Built from `50a4ebfa` with timing instrumentation in the existing viewer diagnostic. Use `RUDRA.exe --view-check report.json --movie RUDRA-QA-96.mp4 --out <existing-directory> --frame 48 --playback-check --playback-benchmark`. Add `--every-frame` for the second mode. Choose fresh paths. Keep the window visible. GRABBED reports capture success only. Compare the passes with the source rate separately.
- The diagnostic suppresses automatic source replacement. It leaves the renderer, grade, layout and user preferences untouched. This exercise covers the analytic route only.
- [First default run](../reports/rc1_app_audit/playback/normal/report.json), [every-frame run](../reports/rc1_app_audit/playback/every/report.json), [second default run](../reports/rc1_app_audit/playback/normal2/report.json) and [combined measurements](../reports/rc1_app_audit/playback/summary.json) are local evidence.
- [Isolated FFmpeg control](../reports/rc1_app_audit/playback/decode.json) replayed the observed sequential feeder command with the packaged FFmpeg. Each run read 525,312,000 bytes for 95 RGB48 frames. Rates were 241.5, 235.8 and 217.3 fps. This excludes raw sequential decode alone as the explanation. It does not isolate seek fallback, reconstruction, UI work, GPU upload or presentation. Those stages need profiling before choosing a fix.
