# RUDRA 1.5 engineering evidence, 15 December 2026

**Hold release.** Development evidence only. The 192 frozen scores and 20 reserved comparisons were untouched. No changes to the desktop, Queue, shipment defaults or 0.10-stop gate. [Registrations](../configs/experiments/) carry the pass rules. Figures below are measurements. Suggested next steps are engineering judgments.

## 1. Decide smoothing and separate motion from flicker

Keep 0.25 s. The g02_lag_resume run reused 54 existing 96-frame lossless synthetic exports, checked the five partial traces and excluded Tears of Steel. Both candidates exceeded two extra settling frames on 11 of 18 clips at 24 fps. The worst delays were 17 frames for 0.5 s and 31 for 1 s. Neither qualifies. No new default or extra score is warranted. A future candidate needs trail, cut, reversal and multi-rate coverage in addition to settling. [Lag data](../reports/h0/lag96.json)

The g02_truth_partition diagnostic reproduced all clipped-band legacy results on the 86 eligible mix2 validation clips. The legacy counts were 25 failures, 10 passes and 51 unmeasured. For the 25 failures the 4,650,672 comparisons split as follows.

| Independent paired HDR at analysis resolution | Pairs |
|---|---:|
| All channels within 0.01 stop over the 3 by 3 neighbourhood | 101 |
| Centre luminance changed by more than 0.10 stop | 2,286,115 |
| Unknown | 2,364,456 |

None of the 25 had the required 1,000 static comparisons. Across all 86, only three had measurable static support and all three passed. The changed subset's p95 absolute error in signed luminance change exceeded 0.10 stop on all 25 failures. This diagnostic includes reconstruction error. It cannot establish the cause of a failed stillness test. The evidence shows contamination by motion or changing light and leaves genuine instability unresolved. Keep every failure. [Partition data](../reports/h0/truth_partition.jsonl)

Three synthetic pulse checks initially lost coverage because automatic cuts suppressed the transition. Under g02_known_cuts the continuous synthetic source supplied its known empty cut list. All four controls passed, including the automatic-cut coverage regression. Stored clips kept their original cut logic. Inspect resets alongside time traces on locked real footage.

## 2. Locate delivery changes

Later checks extended the initial study below. See the [six-scene comparison](G03_PAIRED_DELIVERY_2026-12-15.md) and [encoder isolation and opt-in QP4 results](G03_ENCODER_ISOLATION_2026-12-15.md). Shipped CRF 12 failed all eight measurable exports. The experimental option passed those same checks at substantially higher bitrate.

G03 used two nine-frame 720p PQ16 development masters. A still pair requires both values in 0.05–10 nits and a master delta at most 0.01 stop. The output limit is 0.10 stop at p95, with 1,000 pairs required. Artist Workshop supplied 96,296 eligible pairs. Modern Buildings Night supplied zero and remains unmeasured at every stage.

| Artist Workshop | Still p95, stops | Changes reduced to ≤0.10 of 2,651,390 larger master changes |
|---|---:|---:|
| Stored RGB16 | 0.0091 | 0 |
| Limited RGB10 | 0.0174 | 12,947 |
| 10-bit YUV 4:4:4 | 0.0275 | 18,638 |
| 10-bit YUV 4:2:0 | 0.0424 | 31,895 |
| x265 CRF 12 from that 4:2:0 | **0.2360 FAIL** | 142,381 |
| Native HDR10 from linear NPY | **0.2230 FAIL** | 135,216 |

[Delivery measurements](../reports/h0/g03_natural_pq.jsonl). The native encode is a separate branch. The controlled HEVC branch shows a large increase after compression on this clip. It does not establish a universal 10-bit limit. Repeat on more eligible scenes, true fades and coloured HLG. Keep delivery results separate from master reports.

## 3. Native checks and operating limits

- G09 and G10. FFV1 lost colour tags on this build and all four initial fixtures failed preflight. Tagged MP4 passed four exact cut comparisons including offsets, fade and flash. Thirteen native conform tests passed. Nine corner tests passed with the new 8 by 5 source-inlier support flag below 35%. RANSAC is unchanged. The original mover score remains outstanding.
- G15. Use `deliver ... --strict-colour --source-space rec2020 --nits-scale 1` only for linear Rec.2020 with one nit per unit. Supply the actual primaries and scale for other sources. Strict mode checks every EXR for conflicting primaries, incurs extra readback and records the interpretation in successful CLI JSON. No silent default change. An explicit declaration can still be wrong.
- G08 and G14. The optional master engine reads saved EXRs, emits running MaxCLL and MaxFALL and withholds final reports on failure or cancellation. CPU PQ and HLG parade tests initially exposed an empty-column error. The corrected integer mapping passed the narrow input checks. The CPU checks cover normalized codes before legal packing. GPU precision, probe, false colour, learned output, Queue and desktop integration remain open. [Option 2 preview only](QA_OPTION_2_PREVIEW.html).
- G16. Five [machine contracts](schemas/README.md) cover batch configuration, persisted state, input analysis and two provenance formats. Local validation used PowerShell Test-Json because Python jsonschema was unavailable. CI YAML parsed. Remote CI remains open. [OFX kit](OFX_HOST_CHECK_1_5.md) passed 65 isolated native checks including 10 SDK host checks. Installed and release binaries differed. Nuke timed out then stopped in licensing. Resolve and Nuke acceptance require the verified candidate in licensed hosts.

## 4. QA cost and regression evidence

G12 alternated off/on, on/off, off/on on two-frame synthetic FFV1 RGB16 deliveries. Wall times include writing and hashing. The revised meter uses parallel counts, an ordered mean and selection of the two percentile ranks.

| Median seconds off → on | [First run](../reports/h0/g12_initial.jsonl) | [Revised](../reports/h0/g12_workers.jsonl) |
|---|---:|---:|
| HD | 0.917 → 1.139, +24.16% FAIL | 0.913 → 1.000, +9.53% PASS |
| UHD | 3.336 → 4.211, +26.24% FAIL | 3.339 → 3.646, +9.18% PASS |

All decoded pixel hashes matched per size within and across runs. Six JSON comparisons matched after removing render path and file digest. The 10% result applies only to the short control. Measure sustained performance, memory, EXR readback and cancellation separately. The samples are too short to establish production headroom.

The layer check initially found OpenCV in CLI QA. Moving source decoding into media cleared it. Windows Release passed 73 targeted native tests including the seven QA goldens. The Python run passed 84 tests and skipped one FFV1 tag fixture. No full installer or cross-platform claim.

The broader Windows native run passed 721 of 721 enabled tests. The single disabled synthetic ACES timing test ran separately and passed, reporting 3,041 ms on this HD fixture. This is a timing observation with no performance target. The build also reported a local variable shadowing warning in still.cpp.

## 5. Remaining order

1. In parallel, obtain independent paired highlight scenes, locked-off real plates and controlled changes. Validate known-look inverses before automatic selection. Retain failed H0–H7 results. Capture real temporal controls with fixed camera and exposure and an independent record of illumination.
2. Expand G03 delivery and G10 motion evidence. Time G12 and G13 on sustained representative jobs. Complete GPU and physical display measurements and validate model-backed reports, hashes and cancellation.
3. Run the licensed host kit and three-system build, install and CI matrix on the same revision. Desktop changes, new defaults and fp16 adoption need owner approval. G05 stays parked and G06 deferred.
4. Freeze the approved candidate and gates before its single score. Preserve failures and coverage. The reserved comparison requires tool access and authorization for external uploads. Finish packaging, notices, guide, release notes and owner release decision. See the [full checklist](REMAINING_1_5_2026-12-15.md) for estimates.
