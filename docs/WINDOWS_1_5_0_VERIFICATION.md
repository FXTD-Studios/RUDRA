# Windows 1.5.0 verification • 22 December 2026

The owner approved the Windows freeze with existing renderer defaults and documented limitations. That approval covers this release scope only. The registered [G02 results](G02_STATUS_2026-12-19.md) remain on record with 46 failures and 17 unmeasured clips. No frozen evaluation was repeated. Physical HDR calibration, unseen material and sustained long-form performance remain unverified.

## Standard HEVC movie delivery

Six Meridian excerpts, 300 frames each at 59.94 fps, were delivered as Main 10 HDR10 and HLG. Each starting time identifies a five-second excerpt. All 12 passed file QC, decode, timing, transfer tags, support, bitrate and flicker checks. Motion error, suppressed motion and decoded Y, Cb and Cr RMSE passed against both matched controls. The still-region p95 limit was 0.100 stop, inclusive. Both dark HLG exports reached the limit. One-second peak limits were 50 Mbit/s for HD at level 4.1 and 160 Mbit/s for UHD at level 5.1.

| Size | Start (s) | Format | Prior p95 | p95 (stops) | Motion p95 | Peak Mbit/s |
|---|---:|---|---:|---:|---:|---:|
| HD | 60 | HDR10 | 0.074 | 0.073 | 0.307 | 29.226 |
| HD | 60 | HLG | 0.091 | 0.082 | 0.342 | 41.398 |
| HD | 330 | HDR10 | 0.062 | 0.056 | 0.320 | 16.108 |
| HD | 330 | HLG | 0.072 | 0.064 | 0.326 | 40.794 |
| HD | 480 | HDR10 | 0.104 | 0.098 | 0.363 | 9.494 |
| HD | 480 | HLG | 0.127 | 0.100 | 0.299 | 41.078 |
| UHD | 60 | HDR10 | 0.086 | 0.070 | 0.308 | 135.091 |
| UHD | 60 | HLG | 0.101 | 0.091 | 0.323 | 129.168 |
| UHD | 330 | HDR10 | 0.064 | 0.057 | 0.272 | 134.823 |
| UHD | 330 | HLG | 0.075 | 0.069 | 0.299 | 136.023 |
| UHD | 480 | HDR10 | 0.113 | 0.083 | 0.388 | 56.227 |
| UHD | 480 | HLG | 0.131 | 0.100 | 0.420 | 139.031 |

The tested CLI at e21b1892 had SHA-256 `e2a6ce20c88bfaa6730174a41b9bfbd208ce5c6f2ee3fa26aee2dc3aaebcb2c7`. The only subsequent production change serialized concurrent cache misses in movie frame extraction for the viewer and tracker. The relinked CLI had SHA-256 `56d33455552b7015ad3cbf96a132ae9509c9fcdd1277b1269b2babdbea760a4c`. Five short exports matched the earlier decoded pixels exactly across default HDR10 and HLG, manual CRF and preset, and QP1. The 12 long checks were run before relinking. See [test method](RC2_PHASE1_VERIFICATION.md) and [paired criteria](RC1_PICTURE_ACCEPTANCE.md).

## Picture review

Tone-mapped previews of the master, HDR10 and HLG at 0.5, 2.5 and 4.5 seconds in each excerpt showed consistent faces, window detail and bright edges against dark backgrounds at review size. Combined renders replayed exactly and preserved black at 1,000 and 4,000 nits. On the separate highlight panel, the optional adaptive mode passed all ten clips. Three default-mode exceptions remain.

| Clip | Default p95 (stops) | Adaptive p95 (stops) |
|---|---:|---:|
| 01V | 0.044 | 0.046 |
| 02V | 0.089 | 0.069 |
| 03V | 0.247 | 0.082 |
| 04V | 0.027 | 0.026 |
| 07V | 0.013 | 0.013 |
| 09V | 0.014 | 0.012 |
| Porch | 0.141 | 0.035 |
| fire | 0.064 | 0.057 |
| testwindow | 0.014 | 0.014 |
| water | 0.150 | 0.057 |

## Local regression

All 351 desktop tests and 105 conformance tests passed after the cache fix. Of 769 enabled native tests, 767 passed in the standard run. The other two passed separately with the verified codec helper and seven shadow fixtures (336 frames). The disabled ACES timing check also ran successfully. The concurrency and tracking regressions each passed ten repetitions. The targeted Python suite passed 104 tests and 13 subtests. Both Blender checks passed separately.

The two Windows jobs on the last pushed revision passed. The [native workflow](https://github.com/FXTD-Studios/RUDRA/actions/runs/51153369912) did not pass overall because both macOS jobs were cancelled. The local freeze has separate Windows test evidence. Public publishing, signing and clean-machine installation are separate from these checks.
