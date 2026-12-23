# RUDRA 1.5 RC2 development verification, 22 December 2026

**Release hold for standard HEVC quality.** Physical HDR calibration is a documented limitation. The experimental 12-bit movie helper remains outside the public package. See [Camera pixel profiles](DEAD_PIXELS_RC2.md) for the experimental finder and its accuracy limits.

## Release rehearsal on Windows

The viewer now retains the display transfer information obtained when refreshing the swapchain target. The ASUS still skipped one frame across eight passes with this change alone. The app now also queues a due playback request when rendering finishes with an expired timer. A newer request supersedes it. The media clock, skip threshold, scope age limit and renderer defaults are unchanged.

The rebuilt Windows executable had SHA-256 `FC6C300E10526AFA69AF32D3F7C0E93CE057569A53C848675E4AE38C160563C2`. The ASUS PA279CRV ran at 60 Hz with scRGB. Each run used two passes on the repeated 576-frame UHD60 fixture below, with a 512-pixel proxy and 1,600 pixels on pause. Local reports are in `build/scope-dev/bench/final0[345]s0-uhd60-576-*/report.json`.

| Scopes | Passes | Viewer submissions | Skips | First advance, cold / repeat (ms) | GPU updates per pass |
|---|---:|---:|---:|---|---:|
| CPU | 4 | 2,300 | 0 | 429–432 / 204–223 | — |
| GPU | 6 | 3,450 | 0 | 475–557 / 193–221 | 573 |

The longest recorded GPU refresh gap was 47 ms. These short tests measure submissions. Sustained physical scanout under other loads remains unverified. Both six-patch HDR cards and both screen moves passed again after caching the transfer.

The isolated public staging check exercised FFV1 RGB16, HDR10 and HLG. Native delivery tests passed 118 cases with one internal helper skip. A desktop workflow stalled at frame two while a long render was running. It passed alone and all 63 desktop delivery tests passed on an unloaded repeat. After the scheduling fix, all 25 targeted desktop tests passed.

All 12 retained native controls passed format, timing, sidecar QC and FFmpeg error-stop decode checks. Their saved scores had five failures against the 0.100-stop flicker limit. UHD HLG at 60 seconds scored 0.101. At 480 seconds HD HDR10 and HLG scored 0.104 and 0.127, and UHD scored 0.113 and 0.131. A fresh 300-frame packaged HD HLG render at 480 seconds independently reproduced 0.127 over 17,148,113 pairs with successful file QC. The other eleven results are historical controls. The [experimental panel](RC1_PICTURE_ACCEPTANCE.md) used two operator-selected profiles.

For a new candidate use a fresh directory with the six prepared excerpts. Run `tools/g03/long_check.py render --standard --cli <candidate> --out <directory>` followed by `tools/g03/long_check.py score --standard --out <directory>` with the project Python. The second command writes `g03_standard_scores.jsonl` and exits unsuccessfully on failed QC, missing support, excess flicker or exceeded level budget. Use a new directory per build because render resumes existing outputs.

## Historical follow-up after commit 047f2fa2

**The LG and ASUS passed digital HDR readback. The release hold remains open.** The release rehearsal above supersedes these earlier release conditions.

### Windows display selection

On this mixed-DPI desktop the embedded viewer initially reported the PA279CRV peak on the LG. A diagnostic that forced scRGB returned an 8-bit buffer and was removed. The viewer now checks the actual monitor handle when drawing and obtains the peak from that monitor's DXGI descriptor on D3D12 PQ desktops. Qt still checks format support. The test card centers its window where Qt's scaled lookup and the actual display agree. See the [Qt 6.8.3 output selection code](https://github.com/qt/qtbase/blob/v6.8.3/src/gui/rhi/qrhid3dhelpers.cpp).

Both monitors passed all six scRGB patch checks separately and after moving the viewer in both directions. The ASUS reported 417.71 nits and read back 417.5 for the three highlights above that peak. The LG reported 1,499 nits and read back 600, 1,000 and 1,498.8 nits for the 600, 1,000 and 2,000 nit patches. Both preserved 10, 100 and 203 nits. These figures describe the swapchain. They cannot establish actual panel brightness or tone mapping.

### 4K60 playback

The 576-frame test fixture repeats the earlier 96-frame UHD clip six times by stream copy for 9.6 seconds. It tests throughput on repeated material. Frame zero is already visible. Each pass has 575 expected advances. Viewer submissions matched delivered advances throughout. The viewer used a 512-pixel preview and restored 1,600 pixels on pause. The benchmark now waits on Qt events without a polling sleep. Its timing differs from earlier panels.

The app shares read-only engine buffers with the viewer and measurement worker and reuses small upload buffers. The viewer combines pending view changes with the next high-rate submission, with a 34 ms fallback on stalls. It retires GPU readbacks before deciding whether CPU scope binning is necessary. The clipping lane uses the measured frame index. A proxy can start preparation half a frame early. The end deadline and two-frame readback age limit are unchanged.

| Panel | Display | Scopes | Pass | Submitted | Skipped | Draws | GPU updates | Longest GPU gap ms | First ms | Total ms |
|---|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 25 | PA279CRV | cpu | 1 | 570 | 5 | 574 | 0 | - | 772 | 10473 |
| 25 | PA279CRV | cpu | 2 | 571 | 4 | 572 | 0 | - | 304 | 9945 |
| 25 | PA279CRV | gpu | 1 | 560 | 15 | 563 | 528 | 56 | 781 | 10465 |
| 25 | PA279CRV | gpu | 2 | 564 | 11 | 565 | 541 | 71 | 281 | 9966 |
| 25 | LG TV SSCR2 | cpu | 1 | 575 | 0 | 576 | 0 | - | 531 | 10162 |
| 25 | LG TV SSCR2 | cpu | 2 | 575 | 0 | 578 | 0 | - | 219 | 9837 |
| 25 | LG TV SSCR2 | gpu | 1 | 575 | 0 | 577 | 573 | 32 | 692 | 10327 |
| 25 | LG TV SSCR2 | gpu | 2 | 575 | 0 | 577 | 573 | 31 | 206 | 9814 |
| 27 | PA279CRV | hidden | 1 | 573 | 2 | 576 | 0 | - | 681 | 10373 |
| 27 | PA279CRV | hidden | 2 | 573 | 2 | 574 | 0 | - | 264 | 9902 |
| 28 | PA279CRV | gpu | 1 | 575 | 0 | 577 | 573 | 46 | 507 | 10138 |
| 28 | PA279CRV | gpu | 2 | 575 | 0 | 577 | 573 | 33 | 185 | 9819 |
| 28 | LG TV SSCR2 | gpu | 1 | 575 | 0 | 577 | 573 | 35 | 647 | 10267 |
| 28 | LG TV SSCR2 | gpu | 2 | 575 | 0 | 577 | 573 | 37 | 215 | 9826 |
| 28 | PA279CRV | cpu | 1 | 558 | 17 | 561 | 0 | - | 715 | 10414 |
| 28 | PA279CRV | cpu | 2 | 568 | 7 | 569 | 0 | - | 337 | 10019 |
| 28 | LG TV SSCR2 | cpu | 1 | 575 | 0 | 576 | 0 | - | 570 | 10206 |
| 28 | LG TV SSCR2 | cpu | 2 | 575 | 0 | 578 | 0 | - | 224 | 9845 |

The LG delivered all 575 advances on each pass in both panels with either scope path. ASUS GPU results varied from 15 and 11 skips to zero skips. ASUS CPU results varied from 5 and 4 to 17 and 7 skips. Closing scopes still cost two skips per pass on the ASUS. The variation remains unresolved. Do not claim sustained, drop-free 4K60 across displays.

Panel 25 and the rebuilt panels 27 and 28 use the same playback changes. A trial timeline repaint change between builds was removed. GPU gaps exclude startup and tail. CPU and closed scopes have no GPU callbacks. Total time includes startup. Even a successful submission does not establish physical scanout.

The local verification ran 37 desktop and 10 core tests, 24 viewer comparisons within one 8-bit code and all eight D3D12 scope reference fixtures. Local reports are in `build/scope-dev/bench` under `panel25s*`, `panel27s*`, `panel28s*` and `confirmed-*.json`. No package was published.

## Earlier playback and scopes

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

## Earlier display verification

The initial D3D12 cards reported SDR on both screens. On repeat, PA279CRV exposed scRGB with 417.71 nits reported peak. The 10, 100 and 203 nit values read back correctly. The 600, 1000 and 2000 nit patches all read 417.5 at the swapchain. All six passed the expected clamp check. LG TV SSCR2 still exposed SDR. Moving from LG to PA279CRV switched to scRGB and passed. Moving back restored SDR. These are digital readbacks. LG HDR output and physical brightness remain unverified. See `second-card-*.json` and `move-*.json` under the benchmark directory.
