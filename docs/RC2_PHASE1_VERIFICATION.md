# RUDRA 1.5 RC2 development verification, 22 December 2026

**Release hold.** This local build has not been packaged. See [Camera pixel profiles](DEAD_PIXELS_RC2.md) for the experimental finder and its accuracy limits.

## Playback and scopes

The Windows D3D12 test starts on frame zero of a 96-frame clip. Each pass has 95 possible advances. Earlier reports counted callbacks. On a 4K60 run the app reported 95 callbacks while the viewer submitted only 66 frames. The updated viewer submits each analytic proxy inline and avoids redundant Qt redraws. The probe counts successful playback submissions once per frame, excluding redraws. It cannot measure physical scanout.

The preview remains 512 px wide and the paused preview returns to 1600 px. Source and media scans yield between samples. High-rate previews buffer up to four prepared frames before first delivery, limit decoder and filter threads, and allow one extra frame of scheduling jitter against the media clock. Text panels update every sixth advance during high-rate proxy playback. The renderer defaults and GPU scope opt-in are unchanged.

The 10 focused core and 20 desktop tests passed. All eight D3D12 scope fixtures passed the CPU reference comparison. The two-frame age guard remains active. The gap column measures the largest observed interval between GPU callback observations in the test loop. It excludes startup and tail. A dash means fewer than two observations. CPU and hidden modes request no GPU readbacks.

The following results show real variation. Panel 8 selected screens automatically. Panel 9 used explicit indices. Panel 10 added total draws and refresh reporting. The second panel 10 target did not match and is excluded. All completed passes below had matching viewer and application counts. The GRABBED result only confirms capture. Neither sustained real-time playback nor reliable scope refresh is established.

| Run | Display | Output | Source and scopes | Pass | Submitted | Skips | First ms | Total ms | GPU updates | Max gap ms |
|---|---|---|---|---:|---:|---:|---:|---:|---:|---:|
| panel8 | LG TV SSCR2 | SDR | 1920x1080-24-gpu | 1 | 95 | 0 | 426 | 4427 | 94 | 110 |
| panel8 | LG TV SSCR2 | SDR | 1920x1080-24-gpu | 2 | 95 | 0 | 176 | 4165 | 94 | 117 |
| panel8 | PA279CRV | SDR | 1920x1080-30-gpu | 1 | 61 | 34 | 664 | 3962 | 8 | 809 |
| panel8 | PA279CRV | SDR | 1920x1080-30-gpu | 2 | 65 | 30 | 183 | 3462 | 27 | 509 |
| panel8 | LG TV SSCR2 | SDR | 1920x1080-60-cpu | 1 | 88 | 7 | 425 | 2090 | 0 | – |
| panel8 | LG TV SSCR2 | SDR | 1920x1080-60-cpu | 2 | 90 | 5 | 156 | 1804 | 0 | – |
| panel8 | PA279CRV | SDR | 1920x1080-60-gpu | 1 | 38 | 57 | 685 | 2395 | 2 | 953 |
| panel8 | PA279CRV | SDR | 1920x1080-60-gpu | 2 | 47 | 48 | 163 | 1863 | 1 | – |
| panel8 | PA279CRV | SDR | 3840x2160-24-gpu | 1 | 78 | 17 | 844 | 5038 | 49 | 328 |
| panel8 | PA279CRV | SDR | 3840x2160-24-gpu | 2 | 73 | 22 | 345 | 4426 | 41 | 295 |
| panel8 | PA279CRV | SDR | 3840x2160-30-gpu | 1 | 58 | 37 | 840 | 4148 | 10 | 760 |
| panel8 | PA279CRV | SDR | 3840x2160-30-gpu | 2 | 61 | 34 | 328 | 3719 | 15 | 1060 |
| panel8 | LG TV SSCR2 | SDR | 3840x2160-60-cpu | 1 | 80 | 15 | 638 | 2337 | 0 | – |
| panel8 | LG TV SSCR2 | SDR | 3840x2160-60-cpu | 2 | 90 | 5 | 218 | 1856 | 0 | – |
| panel8 | PA279CRV | SDR | 3840x2160-60-gpu | 1 | 42 | 53 | 729 | 2467 | 1 | – |
| panel8 | PA279CRV | SDR | 3840x2160-60-gpu | 2 | 52 | 43 | 307 | 1979 | 5 | 181 |
| panel9s0 | PA279CRV | SDR | 3840x2160-60-cpu | 1 | 45 | 50 | 742 | 2460 | 0 | – |
| panel9s0 | PA279CRV | SDR | 3840x2160-60-cpu | 2 | 50 | 45 | 384 | 2044 | 0 | – |
| panel9s0 | PA279CRV | SDR | 3840x2160-60-gpu | 1 | 42 | 53 | 795 | 2555 | 3 | 606 |
| panel9s0 | PA279CRV | SDR | 3840x2160-60-gpu | 2 | 47 | 48 | 308 | 2044 | 1 | – |
| panel9s0 | PA279CRV | SDR | 3840x2160-60-hidden | 1 | 46 | 49 | 712 | 2448 | 0 | – |
| panel9s0 | PA279CRV | SDR | 3840x2160-60-hidden | 2 | 51 | 44 | 332 | 2010 | 0 | – |
| panel9s1 | LG TV SSCR2 | SDR | 3840x2160-60-gpu | 1 | 85 | 10 | 572 | 2248 | 66 | 134 |
| panel9s1 | LG TV SSCR2 | SDR | 3840x2160-60-gpu | 2 | 89 | 6 | 250 | 1899 | 76 | 54 |
| panel10s0 | PA279CRV | scRGB | 3840x2160-60-gpu | 1 | 80 | 15 | 637 | 2330 | 53 | 132 |
| panel10s0 | PA279CRV | scRGB | 3840x2160-60-gpu | 2 | 71 | 24 | 225 | 1860 | 31 | 303 |

Reports are under `build/scope-dev/bench`. Panel 8 and 9 executable SHA-256 was `387D571463066F5CE58910F33E4F51E4DB0E9C255E1CAA1423CC720D421C3E4B`.

## Experimental 12-bit exports

The [documented helper](../tools/codec12/README.md) matched SHA-256 `DB2D86E4CE20DB54ADDA7C3ED2B9F37965A717CD2CDDC1A6F8763D82E1AC528A`. Three native and three desktop test invocations passed, covering legal codes, straight alpha, batch selection, local ACES model exports and refusal without the helper. Stock FFmpeg decoded 3,505 luma and 3,585 chroma levels per channel on aligned test blocks in XQ, 444 and HQX. Detailed pattern mean absolute error in 12-bit codes was 0.74, 1.85 and 3.71 respectively. ProRes alpha recovered all 4,096 levels. Logs are under `build/scope-dev/phase1-precision`.

Keep the experimental helper out of the public package pending independent Apple and Avid validation, chroma siting, MXF interchange, long UHD tests on this helper and redistribution review.

## Display verification

The initial D3D12 cards reported SDR on both screens. On repeat, PA279CRV exposed scRGB with 417.71 nits reported peak. The 10, 100 and 203 nit values read back correctly. The 600, 1000 and 2000 nit patches all read 417.5 at the swapchain. All six passed the expected clamp check. LG TV SSCR2 still exposed SDR. Moving from LG to PA279CRV switched to scRGB and passed. Moving back restored SDR. These are digital readbacks. LG HDR output and physical brightness remain unverified. See `second-card-*.json` and `move-*.json` under the benchmark directory.
