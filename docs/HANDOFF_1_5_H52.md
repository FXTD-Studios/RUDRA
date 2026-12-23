# RUDRA 1.5 | Session handoff after H52

19 December 2026 · **Release on hold** · **Next experiment H53** · Windows workspace `D:\A.I\Devlopments\rudra`

## Paste this into the next session

> Continue RUDRA 1.5 from docs/HANDOFF_1_5_H52.md in the existing Windows workspace. Read AGENTS.md and the required archived handoff and progress entry first. Verify the live tracker and saved H52 evidence. If H53 is still next, implement and test the quiet-highlight experiment, starting with Studio Kontrast 02. Preserve Shanghai Bund, the five earlier regressions and the original master gate. Use the existing OCIO 2.6 environment and disjoint development scenes. Report measured results, failures, missing coverage and the next step. Update the roadmap and dashboard. Keep production defaults and saved shots unchanged. Do not publish, upload, commit or push.

## Start here

1. Read [AGENTS.md](../AGENTS.md), [archived handoff](../archive/docs/CURRENT_HANDOFF.md) and the newest entry at the **top** of [production progress](../archive/docs/PRODUCTION_PROGRESS.md). Historical approval requests are not pending actions.
2. Check [live tracker data](rudra-progress.js), [dashboard](RUDRA-Progress.html) and [release checklist](REMAINING_1_5_2026-12-15.md) for newer work. This file is a snapshot for the RUDRA repository. Radiance Studio and WAN are separate projects.
3. Preserve the existing working tree. It contains staged, unstaged and untracked work, including research scripts. Reports and caches are local. A fresh clone alone cannot reproduce this state. Do not reset, clean, switch branches or overwrite existing results. Follow the project Git rules. Use only `git --no-optional-locks` for reads. Any authorized commit or push must use the Windows host and the required FXTD Studios Research credit.

## H52 evidence

[Report](G01_H52_ADAPTIVE_2026-12-19.md) · [Plan](../configs/experiments/h52_adaptive_1_5.json) · [Audit](../reports/h0/h52_adaptive/audit.json) · [Studio replay](../reports/h0/h52_adaptive/studio.json) · [33-frame repeat](../reports/h0/h52_adaptive/long.json) · [Test results](../reports/h0/h52_adaptive/tests.xml)

153 synthetic panoramas, including 32 new scenes. The nine-frame pans were 480 × 270 with ACES 1.3 and 2.1. Of 306 views, 250 met primary support. Only 98 had enough clipped pairs. The 33-frame repeat is separate. These results do not qualify real camera footage, full-resolution performance or production release.

| Check | Result and interpretation |
|---|---|
| Absolute clipped flicker | 98/98 at or below 0.10 stop |
| Relative clipped flicker | 97/98 at or below shipped p95 plus 0.01 stop |
| Primary motion | 202/202 measured checks passed on a different pixel mask |
| Moving mean absolute error | Lower than H50 in 10/10 panel and look comparisons, higher than shipped in 10/10 |
| Stable mean absolute error | Lower than shipped in 10/10, slightly higher than H50 in 10/10 |
| Picture quality | 20% improvement and 50% coverage requirements still unmet. Contrast, hue, colour and missing temporal support vary by panel. |
| Regression suite | 223 passed. This verifies calculations and code behaviour only. |
| Original 192 masters | 129 passed, 46 failed, 17 unmeasured. Keep these results separate from the development pans. |

## H53 experiment brief

**The first failing stage is H41 adjacent.** On H52 fresh view `13_aces2`, Studio Kontrast 02, shipped p95 was 0.021 stop. The relative limit was 0.031. H41, H50 and H52 each measured 0.033. Of 54,948 pairs, H41 increased crossings from 1,619 to 2,807. Of the 1,188 new crossings, 122 were stable in HDR, including 113 in flatter regions. Changing only H52’s restoration allowance leaves the earlier boost in place.

1. Reproduce this view from `tmp/h52_inputs`. Inspect [H40 select](../tools/h0/h40_maxima.py), [H41 adjacent](../tools/h0/h41_temporal.py), [H43 rendering](../tools/h0/h43_assist.py), [H50 guard](../tools/h0/h50_shot.py) and [H52 restoration](../tools/h0/h52_adaptive.py). H43 computes the spatial target before invoking the guard.
2. **Proposed, untested approach.** Create a separate H53 experiment. Compare a conservative limit on the early boost in quiet shots against unchanged shipped, H50 shot and H52 adaptive controls. Estimate quietness from decoded SDR and shipped light. Reset at cuts. Keep HDR truth, source codes, QA masks, look labels and scene identity out of filtering. Record the hypothesis, limits and scene selection before scoring.
3. Recheck all five saved panels and both lengths of Shanghai Bund. For another 32 disjoint scenes, the suggested next block is zero-based `start=128`, ranks 129–160 in the same 416-scene training split. Verify disjoint IDs and source hashes first. Do not use the frozen set or 20 reserved comparison clips.
4. Keep both clipped limits independent. The general temporal check can miss absolute failures when shipped also fails. Require primary motion p95 no more than shipped plus 0.02 stop on supported views. Report missing support separately. Compare moving and stable signed-step errors by panel and look, including H52. Keep the existing picture, coverage, colour, contrast and exposure checks. Preserve failures and avoid pooling away a regression.
5. Add regression tests, verify prior scores and record evidence in a new results directory. Update the [checklist](REMAINING_1_5_2026-12-15.md) and [tracker](rudra-progress.js), run `python tools/update_progress_snapshot.py`, then confirm the offline snapshot matches. Keep failed experiments disabled.

### Required regression views

| Panel | View | Reference result in stops |
|---|---|---|
| H52 fresh | 13_aces2 Studio Kontrast 02 | 0.033, must reach 0.031 or lower |
| H18 | 19_aces1 and 19_aces2 Shanghai Bund | Nine frames 0.094 and 0.100. At 33 frames both 0.094. H52 restored zero extra changes on the short shot. |
| H18 | 05_aces1 Cedar Bridge Sunset | 0.058 |
| H49 | 02_aces1 Evening Road sky | 0.071 |
| H50 | 09_aces1 Short Tunnel | 0.054 |
| H50 | 25_aces1 and 25_aces2 TV Studio | 0.071 and 0.044 |

### Local inputs and tooling

| Panel | Cached directory | H52 evidence folder under `reports/h0/h52_adaptive` |
|---|---|---|
| H18 | `tmp/h18_inputs` | `h18` |
| H49 | `tmp/h49_inputs26` | `h49` |
| H50 | `tmp/h50_inputs` | `h50` |
| H51 | `tmp/h51_inputs` | `h51` |
| H52 | `tmp/h52_inputs` | `fresh` |

Use [cache selection](../tools/h0/h49_cache.py), [scoring harness](../tools/h0/h50_report.py), [audit](../tools/h0/h52_audit.py) and [long replay](../tools/h0/h42_long.py). The shared harness checks historical controls by arm name. Keep the H50 shot arm available and verify H52 adaptive separately. Use fresh output names. The full H52 reproduction commands are in the H52 report. Check free disk before creating another cache. D had about 13 GB free at handoff.

### PowerShell baseline verification

Run from the existing repository. The default Python environment has OCIO 2.5.2 and lacks the required ACES 2.1 configuration. Use the isolated development environment below without changing installed dependencies.

~~~powershell
Set-Location -LiteralPath 'D:\A.I\Devlopments\rudra'
$env:OPENBLAS_NUM_THREADS = '1'
$py = 'tmp/venv_ocio26/Scripts/python.exe'
Get-PSDrive D
Get-Command ffmpeg
& $py -c "from tools.h0.h49_cache import a; assert all(a.sdr_paths.ocio_available(k) for k in a.LOOKS); print(a.MANIFEST, a.screen.b0.CLI)"
& $py -c "from pathlib import Path; import json; from tools.h0.h52_audit import audit; p=Path('reports/h0/h52_adaptive'); assert audit(p)==json.loads((p/'audit.json').read_bytes()); print('H52 audit matched')"
$cases = Get-ChildItem tests -File | Where-Object Name -Match '^test_h\d+_.*\.py$' | ForEach-Object FullName
$testRoot = 'tmp/h52_verify_' + [guid]::NewGuid().ToString('N')
& $py -m pytest -q -p no:cacheprovider --basetemp=$testRoot $cases
~~~

## Remaining roadmap

The four current tasks below overlap release requirements. Do not count them as additional release gates. G10 passed support replay on 1,440 recorded pairs. General tracking accuracy remains a separate question.

### Current tasks

| ID | Area | Status | Remaining work |
|---|---|---|---|
| H53 | Quiet highlights | Next | Limit the earlier H41 boost on quiet shots and recheck all known failures and new scenes. |
| V08 | Delivery endurance | Pending | Extend QP4 to longer material, check size, memory and cancellation. |
| V09 | Grade defaults | Pending | Resolve omitted lossy_source behaviour with owner approval. |
| V10 | Independent edit validation | Pending | Check weak cuts, one-frame inserts and lighting changes on another production. |

### 13 active release checks

| ID | Area | Status | Remaining work |
|---|---|---|---|
| G01 | Highlight reconstruction | Research | H52 cleared absolute flicker checks. Relative stability, motion accuracy, gain and coverage remain open. |
| G02 | Master stability | Failed | Resolve 46 failures and 17 unmeasured clips across 192 masters. |
| G04 | Real light stability | Footage | Capture locked shots of clipped lights, windows and reflections with moving controls. |
| G09 | Cut detection | Failed | Offline review missed two of 38 new edits. Production still misses 19. Use a verified edit list. |
| G03 | HDR10 and HLG exports | Failed | Default failed all four HD/UHD comparisons. QP4 passed all four with larger files. Long and diverse tests remain. |
| G08 | Check and Queue | Testing | Windows native and offscreen checks passed. Five model stand-in tests skipped. Cross-platform CI open. |
| G15 | Colour metadata | Testing | Use an explicit lossy_source for matched direct and batch grades. Automatic selection still differs on H.264. |
| G11 | AI fill precision | GPU review | Inspect changed pixels, motion, peak accuracy, memory and speed before adoption. |
| G12 | QA overhead | Testing | One-second QA timing passed at 4.3% HD and 3.5% UHD. Long-shot memory and cancellation remain. |
| G13 | Render speed | Testing | Repeat matched runs and confirm identical image bytes and metadata. |
| G14 | HDR scopes | Hardware | CPU scope and offscreen checks passed. GPU and calibrated display checks remain. |
| G16 | Reports and OFX | Host access | All six contracts passed locally on 41 samples. OFX test host passed 10/10. Remote CI, Resolve and Nuke remain. |
| G07 | Final comparison | Access | Keep 20 clips reserved for four tools. Obtain access and permission before uploads. |

### 5 publication requirements

| ID | Area | Status | Remaining work |
|---|---|---|---|
| P01 | Final picture audit | Pending | Check Auto routes, saturated colours, residual specks and AI fill. |
| P02 | Frozen evaluation | Pending | Freeze settings and criteria before the single approved scoring run. |
| P03 | Clean installations | Pending | Verify app and installer builds on Windows, Linux and macOS. |
| P04 | Release materials | Pending | Verify credits, model cards, guide, release notes, website and showcase. |
| P05 | Owner sign-off | Approval | Owner controls publication, push, merge and tag. |

### Excluded from active release checks

| ID | Area | Status | Remaining work |
|---|---|---|---|
| G05 | Static scene detection | Parked | Owner parked this work. Excluded from the active count. |
| G06 | Exact ACES 2 inverse | Deferred | Experimental until after 1.5. Excluded from the active count. |

## Release boundaries

Keep the analytic defaults, interface, saved shots and release settings unchanged pending owner decisions. Keep experimental QP4 opt-in. The 20 comparison clips remain reserved. External uploads, competitive claims, publication, pushes, merges and tags require authorization. Freeze eligibility and scoring criteria before the single approved final evaluation. Preserve unmeasured inputs and failures. Recheck real-world light stability on locked camera plates with motion controls, licensed host behaviour and calibrated HDR hardware before release.

## Earlier findings

[H49 edge attribution](G01_H49_EDGES_2026-12-19.md) · [H50 shot limits](G01_H50_SHOT_2026-12-19.md) · [H51 tracking](G01_H51_MOTION_2026-12-19.md) · [Delivery and Windows validation](VALIDATION_1_5_2026-12-17.md) · [Camera cut tests](G09_V07_2026-12-17.md)
