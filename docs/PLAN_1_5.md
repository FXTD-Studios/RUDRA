# RUDRA 1.5 plan

Nov 28, 2026 · FXTD Studios

## Goal

RUDRA 1.5 closes the picture-quality gap on everyday Rec.709 and sRGB SDR, where Topaz Hyperion 2.5, Runway Ruby and two other commercial tools (C and D below) lead today, without giving up what they lack: the exact picture below SDR white, local processing and a map of every invented pixel. Target: about 18 weeks from the 1.3.2 release, so roughly early April 2027 (estimate). Work that needs no training comes first; training comes last.

| Measure | Today (1.3.2) | 1.5 target |
| --- | --- | --- |
| Learned route on everyday SDR | Helps only SDR made through ACES 2.0 | Beats the analytic route and the fixed BT.1886 shoulder on held-out camera originals (PU21-PSNR, ColorVideoVDP) |
| Gap to HDRTVDM on HDRTV1K (39 frames) | 14.66 dB PSNR behind | At least half the gap closed |
| Source curve | Picked by hand | Detected per shot, with the reason shown |
| Flicker, ten check shots, AI fill on | 04 analytic fails (0.227 EV); 02V learned 0.118 EV | Every shot at or under 0.10 EV (p95) |
| AI fill time per shot | 10 to 25 min | 5 min or less |
| Published evidence | Internal gates and paper | Blind viewing at 1,000 nits against the SDR original (the head-to-head was dropped on 2 Dec 2026) |
| Ease of use | Manual route and settings | One Auto button |

## Decisions, 30 Nov 2026 (Ahmed)

- **Step 9 closed as level with the fixed roll-off.** The learned shoulder ties the fixed BT.1886 shoulder on real camera footage (Meridian test, 143 shots: 33.97 / 23.94 dB against 33.80 / 23.97 at -3 / +3 EV; FXTD val slightly worse). Its gains are inside the noise and come from the Poly Haven camera moves only. Source: Auto keeps the fixed shoulder, and the learned model stays on file (`configs/models/shoulder_1_5.json`, `configs/experiments/step9_learned_shoulder_1_5.json` `decision_2026_11_30`).
- **1.5 scope (revised later on 30 Nov 2026): everything in the plan.** Steps 10 (time-aware residual) and 11 (AI fill v6), the head-to-head, blind viewing and the paper update are back in 1.5. If a Part B gate fails, its fallback ships (below). Signing and the email to Netflix stay out of 1.5.
- **Super-whites ship in 1.5, no 1.3.4** (revised later on 30 Nov 2026). Finish them on feature/1.5: Windows validation on a real Rec.709 clip with codes 236 to 254, still and log exports, the switched-off controls, then drop the experimental label. This needs a qualifying clip from Ahmed.
- **The repo stays public.**

## Decisions, 5 Dec 2026

- **Step 13 is out of 1.5** (the small model missed its val trigger on 5 Dec: +0.16 dB PU21 at -3 EV, interval -0.33
  to +0.66, against at least +0.3 dB with the interval above 0; as registered, the gate was not run and the fixed
  BT.1886 shoulder stays; `configs/experiments/step13_light_surface_1_5.json` result_2026_12_05).
- **Step 7 closed at 20 steps; FP8 moves to Step 21** (Ahmed). FP8 needs new code and a GPU run with gates, and it
  speeds the model's part only: it is built only if Step 21's profile shows the model is the largest share.
  `configs/experiments/step11_ai_fill_v6_1_5.json` decision_2026_12_05_fp8.
- **Every fix and the new models go into 1.5** (Ahmed, 5 Dec, replacing "no v6 training for 1.5" said earlier the
  same morning): [Part M](#part-m-models-made-right-in-15-ahmed-5-dec-2026), Steps 19 to 24, before the release.
  Training data to 2 h of real footage first; the missing Netflix titles downloaded; Sparks and Chimera into the mix.
- **Reflections on glass go into 1.5, in the desktop app, found automatically with no mask needed** (Ahmed;
  replaces the region-first decision of 4 Dec): Step 24. Its detector is registered and gated like a model; a Mask
  or window stays as an optional override and as the fallback if detection fails its gate.

## Decisions, 4 Dec 2026 (Ahmed)

- **The blind viewing and the paper update follow the release.** 1.5 is released without them; the blind viewing at
  1,000 nits (RUDRA's HDR against the SDR original) and the paper update with its results come after v1.5.0, on the
  released build. The release notes make no claim that depends on them.
- **Step 17 is out of 1.5** (failed its gates A and B on 4 Dec; `configs/experiments/step17_fill_detail_on_master_1_5.json`).

## Decisions, 2 Dec 2026 (Ahmed)

- **No competitor comparison in 1.5.** The head-to-head and its uploads are dropped; the blind viewing compares RUDRA's
  HDR with the SDR original only. RUDRA is judged on its own approach and its own gates.
- **Part S, stunning HDR, joins 1.5** (Steps 13 to 18 below): lamps that glow while white surfaces stay where the grade
  put them, colour kept in highlights, clean skies, the source curve detected and undone exactly, AI fill only where
  nothing is left, and presets and a viewer that show it at its best. Steps 13 to 16 and 18 run on the CPU; Step 17
  (AI fill) and any small model Steps 13 or 16 may need use the GPU. 1.5's release (Step 12) waits for Part S.

## Scorecard: 1.3.2 against 1.5

1.5 moves RUDRA from 51 to 67 out of 70 if every gate passes, and to 63 if the residual model (Phase 3) fails. Scores are FXTD's own, 1 to 5, on the criteria of the 24 Nov competitor comparison plus new rows; 1.5 is projected.

| Criterion | 1.3.2 now | 1.5, all gates pass | 1.5, Phase 3 fails |
| --- | --- | --- | --- |
| Keeps the original picture | 5 | 5 | 5 |
| **Picture quality on everyday SDR** | **2** | **4** | **3** |
| Highlights rebuilt with no settings | 3 | 5 | 4 |
| Detail in fully blown areas (AI fill) | 3 | 4 | 4 |
| Steady over time | 4 | 5 | 4 |
| Control | 5 | 5 | 5 |
| Shows what was invented | 5 | 5 | 5 |
| Delivery formats | 5 | 5 | 5 |
| Works inside Resolve and Nuke, batch | 4 | 5 | 5 |
| AI fill speed and hardware | 2 | 4 | 4 |
| Ease of use | 4 | 5 | 5 |
| Published evidence | 3 | 5 | 4 |
| Signed installer | 1 | 5 | 5 |
| Cost and licence | 5 | 5 | 5 |
| **Total** | **51 / 70** | **67 / 70** | **63 / 70** |

Picture quality stops at 4: the gates prove RUDRA beats its own analytic route, and only the head-to-head can show it matches Topaz, Runway or tool C. Signing depends on SignPath's approval and the Apple Developer account; without them that row stays at 1 and each 1.5 total drops by 4.

## Rules that don't change

Every step below must keep these. A result that breaks one does not ship, however good it looks.

- **The lock.** Below the knee the master equals the analytic inverse of the SDR. Models only add light above it.
- **Local.** Everything runs on the user's computer. No footage leaves it, except the head-to-head uploads Ahmed approves.
- **Same input, same output.** Fixed seeds, no randomness at render time.
- **Shows what it invented.** Every pixel a model draws is in the invented-pixel map.
- **Gated.** Each model is registered before training (as `configs/experiments/` does now), and ships only if it passes the held-out gates.
- **Fallback.** A region that fails a check (flicker over 0.10 EV, pixels changed outside its mask) goes back to the analytic result.
- **Process.** Apache-2.0. Git only from the Windows shell. Credit line `Co-authored-by: FXTD Studios Research <research@fxtdstudios.com>`. Ahmed approves every push, tag, publish and upload.

## Phase 0: ship 1.3.2, take stock (weeks 0 to 2)

Finish 1.3.2 first, then find out how much real HDR footage we already have: the data decides how fast 1.5 can move.

- [x] Confirm the `fix/1.3.2-macos-viewer` release run is green on Windows, macOS and Linux; merge its PR
- [x] `tmp\RELEASE_1_3_2.ps1 -Tag`, release as Latest (28 Nov 2026)
- [ ] Clean-profile install check
- [ ] Send the 1.3.2 installer to the user with the AI fill setup problem
- [x] Open `feature/1.5` from main; 1.3.x takes fixes only from here
- [ ] Inventory the HDR originals on G:\ and D:\ (camera log, RAW, EXR, HDR10): count, length, camera, licence for training
- [ ] List public sources to add: free ARRI, RED, Sony and Blackmagic RAW samples, HdM-HDR-2014, HDRTV1K/4K, Poly Haven HDRIs
- [ ] Pick the held-out set now (whole shots and cameras never used in training), so no later step can touch it

**Exit:** 1.3.2 is published, and the inventory shows enough footage you're allowed to train on for Phase 2. If not, the plan leans harder on public and synthetic data.

## Phases 1 to 5

What each phase builds. The order of work is in the checklist below: Phase 2's data is built during Part A, then Phases 1, 3 and 4 train in Part B, and Phase 5 closes the release.

### Phase 1: a learned shoulder for each shot (weeks 8 to 10)

The cheapest real gain: the fixed BT.1886 shoulder lifted the welder's lamps from +0.87 to +2.42 EV, and a shoulder fitted to each shot should do better.

1. A small network reads the shot and predicts the shoulder's knee, slope and peak, plus which curve made the SDR (BT.1886, sRGB, ACES, a camera's Rec.709 LUT).
2. One answer for the whole shot, so nothing flickers. Runs on the CPU in under a second.
3. Train it on the pairs Phase 2 is building, starting with the ACES and camera-LUT ones already on hand.
4. In the app: **Source: Auto** shows the curve it picked and why. The fixed shoulder stays as a choice.

**Gate:** on the held-out shots, better than the fixed shoulder in PU21-PSNR at -3 and +3 EV, flicker under 0.10 EV, nothing changed below the knee. **Not in 1.5:** closed on 30 Nov 2026 as level with the fixed shoulder on real footage; Source: Auto keeps the fixed BT.1886 shoulder and the learned model stays on file.

### Phase 2: training pairs from real HDR (weeks 3 to 8)

The step that decides success: the model can only learn everyday SDR from everyday SDR paths.

1. **HDR side:** the originals from Phase 0, plus synthetic camera orbits through HDRIs (as tool D did).
2. **SDR side, many real paths per shot:** ARRI K1S1, RED IPP2, Sony s709, ACES 1.x and 2.0, Resolve's DRT, BT.2390 and Hable tone maps, random grades.
3. **Damage real files carry:** 8-bit H.264 and HEVC 4:2:0 at several bitrates, resizing, sharpening, ±2 EV.
4. Store each pair with its path and settings, so any result can be traced back.
5. Build the held-out test set from Phase 0's list only.

**Gate:** a data report: hours of footage, number of shots and cameras, a mix of curves and content (skies, lamps, windows, faces, night).

### Phase 3: a time-aware residual on the analytic inverse (weeks 10 to 15)

The main quality work: learn what the analytic inverse misses, without replacing it.

1. The network predicts only a gain in log space above the knee, conditioned on the Phase 1 curve.
2. It sees a window of about 5 frames, or the previous output warped by optical flow, never one frame alone. This fixes 02V-style flicker at its source.
3. Losses: PU21 and HDR-VDP for the picture, F2F and t-LPIPS for steadiness, a penalty on any change below the knee.
4. Runs fast enough for the OFX plug-in on a mid-range GPU (to be measured).
5. Replaces today's learned ACES 2.0 route for everyday SDR; the ACES 2.0 model stays for ACES-made SDR.

**Gate:** beats the analytic route and Phase 1 on held-out PU21-PSNR and ColorVideoVDP, flicker under 0.10 EV on all ten check shots, and closes at least half the 14.66 dB HDRTV1K gap.

### Phase 4: AI fill v6, faster (weeks 11 to 16)

For regions with nothing left to recover, such as a blown sky or a lamp core.

1. **v6 paints in ACEScct**, so it draws light levels, not SDR-looking texture. Still limited to the mask, still with the per-region fallback.
2. **Faster:** distil 30 steps to about 8 and run in FP8. First a cheap test: fewer steps on the check shots.
3. **Auto mask:** fill only where Phase 3 has no data to work with. If v6 ships without Phase 3, the mask is today's clipped areas (max(R, G, B) at the fill's threshold, code 250 by default).
4. Same provenance and registration as v4 and v5; the LoRA goes on Hugging Face only after it passes.

**Gate:** 5 minutes or less per shot, flicker under 0.10 EV (the 04 analytic failure fixed), no pixels changed outside the mask.

### Phase 5: Auto, proof and release (weeks 16 to 18)

1. **Auto button:** curve, route, whether AI fill is needed (by its own checks), preset, and the reason in one line.
2. **OFX:** Phase 3's route and the v6 fill in Resolve and Nuke; OFX 1.5 colour management so the host hands the right input.
3. **Head-to-head:** the ten D:\video shots plus about 50 public camera clips against Ruby, Hyperion 2.5 and tools C and D, with D's published metrics. Needs Ahmed's OK and budget for the uploads.
4. **Blind viewing** at 1,000 nits; update the paper with the results.
5. **Release:** SignPath signing if approved, release notes, website, user guide, models on Hugging Face.

**Gate:** every gate above green, the head-to-head published, a signed installer. Where a Part B step fails or is deferred, its gate is replaced by its fallback's: Auto uses the fixed BT.1886 shoulder, today's routes and AI fill v5, and the release needs Part A's checks and the branch release run green.

**1.5 as decided on 30 Nov 2026 (revised the same day):** every phase is in 1.5; where a Part B gate fails, its fallback ships. Signing is not part of the 1.5 gate.

## Timeline

Weeks from the 1.3.2 release (the doc has this as a drawn chart). Training rows are marked.

| Step | Weeks |
| --- | --- |
| 1 · Release 1.3.2 | 0 to 1 |
| 2 · Set up 1.5 | 1 to 2 |
| 3 · Footage inventory | 1 to 2 |
| 4 · Early head-to-head | 1 to 2 |
| 5 · Quality by rule | 2 to 4 |
| 6 · Fixes | 2 to 7 |
| 7 · Speed, Auto, OFX colour | 4 to 7 |
| 8 · Training data (no GPU) | 3 to 8 |
| 9 · Learned shoulder (training) | 8 to 10 |
| 10 · Residual model (training) | 10 to 15 |
| 11 · AI fill v6 (training) | 11 to 16 |
| 12 · Proof and release | 16 to 18 |
| **RUDRA 1.5 release** | **week 18** |

Part A (Steps 1 to 8) needs no training and could ship as an interim release around week 8; the pace after that is set by the residual model (Step 10).

## Risks and decisions

| Risk | What happens | Fallback |
| --- | --- | --- |
| Too little real HDR we may train on | Phase 3 can't beat the analytic route | More synthetic orbits and public sets; ship Phase 1 alone as 1.5's quality step |
| Phase 3 flickers or drifts | Fails the 0.10 EV gate | Per-region fallback to Phase 1; one answer per shot instead of per frame |
| v6 distillation loses quality | Fill faster but worse | Keep v5 with 30 steps; FP8 alone |
| GPU time on the studio PC | Training competes with day-to-day work | Train at night; keep the GPU free during other runs (AGENTS.md) |
| Competitors move first | Ruby or Hyperion add masks or plug-ins | Lead with local, plug-in and the lock; publish the head-to-head early |

Decisions needed from Ahmed:

- [ ] Approve the 18-week target and opening `feature/1.5`
- [ ] Which FXTD plates may be used for training
- [ ] Budget and OK to upload the check shots to the four competitors for the head-to-head
- [x] ~~Whether Phase 1 ships early as a 1.5 beta~~ No: Step 9 closed as level on 30 Nov 2026, and the fixed shoulder stays
- [ ] Still open from November: temporal smoothing above code 250 on the analytic route; the default source curve (Auto once Phase 1 passes?)

## Every gap, and where 1.5 closes it

1.5 takes on every gap from the competitor comparison (28 Nov) and every known limit in the 1.3.x release notes. Each one has a checklist step below.

| Gap against competitors | Leader today | Closed by |
| --- | --- | --- |
| Picture quality on everyday SDR | Topaz, Runway, tools C and D | Step 5 (by rule), Steps 8 to 10 (trained) |
| Rebuilt highlights with no settings | Topaz, Runway, tool D | Steps 5 and 7 (Auto, first version), Steps 9 and 12 |
| Detail in fully blown areas | Tools C and D | Step 11 (fill v6, ACEScct) |
| AI fill speed and GPU memory | All four (their GPUs) | Step 7 (fewer steps, FP8), Step 11 (distilled) |
| Published evidence | Tool D (paper, viewer study) | Step 4 (early head-to-head), Step 12 (published) |
| Ease of use | Topaz, Runway | Step 6 (Batch tab, click to pick), Step 7 (Auto) |
| Signed installers | All four | Step 6 (SignPath, Apple Developer) |

| Known limit or open issue | Where it was recorded | Closed by |
| --- | --- | --- |
| 04 analytic fill flickers 0.226 stop (steady pumping the fallback misses) | 1.3.0, 1.3.1 notes | Step 6 (fallback that sees pumping), Step 11 |
| 02V learned route flickers 0.118 stop | 1.3.0, 1.3.1 notes | Step 10 |
| Learned ACES 2.0 route undoes the ACES look on non-ACES SDR (shadows 38 % less saturated on 04) | 1.3.1 notes | Step 5 (warning), Step 10 |
| BT.1886 shoulder is one curve for every shot | 1.3.1 notes | Step 5 (by rule), Step 9 (learned) |
| v5's settings checked on the shots they were chosen on | 1.3.0, 1.3.1 notes | Step 3 (fresh held-out shots), Step 11 |
| On held-out scenes the fill is further from the truth than the reconstruction alone | 1.3.0, 1.3.1 notes | Step 11 gate |
| Release check misses horizontal stripes in a fill | 1.3.1 notes | Step 6 |
| AI fill in the plug-in: about 150 frame-steps a minute | 1.3.2 notes | Step 7, Step 11 |
| No Mask input in Resolve | 1.3.2 notes | Step 6 |
| Keep super-whites still experimental | 1.3.0, 1.3.1 notes | Steps 2 and 6 (finish or drop) |
| Radiance (ComfyUI) nodes lack v5 | 1.3.0 notes | Step 6 (v5), Step 11 (v6) |
| Purple blotches in 09V's doorway, analytic BT.1886 | v4 handoff | Step 6 |
| Frame 1 weakest for structure on every shot | v4 handoff | Step 11 (mirrored pre-roll) |
| v4 region re-render: no second shot passes | v4 handoff | Step 11 (v6 replaces v4) |
| Saturated regions get no re-render | v4 handoff | Step 11 |
| `tools/compare_hdr_renders.py` compares against the wrong source | v4 handoff | Step 4 |
| Release packages built differently from PR CI | 1.3.2 checklist | Step 6 |
| Batch tab: one runner for both routes, presets, the sheet before starting | `docs/PLAN_1_4_BATCH.md` | Step 6 |
| Click to pick a highlight area | `docs/PLAN_1_3.md` | Step 6 |
| Unsigned Windows and macOS packages | All 1.3.x notes | Step 6 |
| Open decisions: smoothing above code 250, 10-bit, default source curve | v4 handoff | Step 2 |

## Checklist, in order

Work top to bottom. **For 1.5 (revised 30 Nov 2026):** every step below is in 1.5, Steps 10 and 11 and all of Step 12 included. (Since then Steps 10 and 11 were run and closed without shipping, and Step 12's blind viewing and paper update follow the release: their open items are not part of the 1.5 sequence.) **Part A** needs no training and comes first; **Part B** is the training, last; **Part C** proves and releases 1.5. Items marked (Ahmed) are git, approvals or publishing, which only Ahmed does.

## Part A: no training (weeks 0 to 8)

### Step 1: release 1.3.2 (week 0 to 1)

**Released 28 Nov 2026:** tag `v1.3.2` at `15bdbb9` on main, with the macOS viewer fixes #107 and #108 after #106's package fix.

- [x] Check the release run on `fix/1.3.2-macos-viewer`: Windows, macOS and Linux green (Ahmed)
- [ ] Shipped still saying "new work goes into RUDRA 2.0" and "fixes only": edit the GitHub release text now (Ahmed), and fix `docs/RELEASE_NOTES_1.3.2.md` on the feature/1.5 branch
- [x] Merge the PR (Ahmed)
- [x] `tmp\RELEASE_1_3_2.ps1 -Tag`, wait for the release run, about 25 min (Ahmed)
- [x] GitHub release published as Latest
- [ ] Install check on a clean profile on Windows, macOS and Linux; send the installer to the user with the AI fill setup problem; ask for `setup.log` if Wan still fails
- [ ] Website 1.3.2 page and handoff note (ask Ahmed before deploying)

### Step 2: set up 1.5 (week 1)

- [ ] Approve the 18-week target and the order: no training first, training last (Ahmed)
- [x] Open branch `feature/1.5` from main (Ahmed)
- [x] Put this plan in the repo as `docs/PLAN_1_5.md`
- [ ] Say which FXTD plates may be used for training (Ahmed)
- [ ] Decide the open questions: smoothing above code 250 on the analytic route, first-class 10-bit, default source curve, Keep super-whites finished or dropped (Ahmed)

### Step 3: footage inventory and held-out set (weeks 1 to 2)

- [ ] List every HDR original on G:\ and D:\ (camera log, RAW, EXR, HDR10), read-only: file, camera, length, resolution, curve → `reports/hdr_inventory_1_5.csv`
- [ ] Check each source's licence; drop anything we may not train on
- [ ] Download the public sets: free ARRI, RED, Sony and Blackmagic RAW samples, HdM-HDR-2014, HDRTV1K/4K, Poly Haven HDRIs
- [ ] Pick the held-out set (whole shots and cameras never used in training) and freeze it with file hashes in `configs/experiments/heldout_1_5.json`

### Step 4: early head-to-head (weeks 1 to 2)

- [ ] Fix `tools/compare_hdr_renders.py` to take one source per method
- [ ] Budget (about $10 to 20, estimate) and OK to upload the ten D:\video shots (Ahmed)
- [ ] Run them through Runway Ruby, Topaz Hyperion 2.5 and tools C and D
- [ ] Compare with RUDRA 1.3.2 (analytic, learned, AI fill v5): range gained, change below white, flicker, colour, a look on an HDR display
- [ ] Write down which kinds of shot each competitor wins: these become the targets for Steps 5 and 9 to 11

### Step 5: picture quality without training (weeks 2 to 4)

- [ ] Shoulder fitted to each shot by rule: knee and peak from how much is clipped, how bright the highlights are, how fast they fall off; same output every run, CPU, nothing below the knee changed
- [ ] Source curve detected by rule (BT.1886, sRGB, ACES) from metadata and code statistics, with the reason shown; the user can override
- [ ] Warning when the learned ACES 2.0 route is used on SDR not made through ACES, suggesting the analytic route
- [ ] Gate: better than the fixed shoulder on the ten check shots and the held-out truth (PU21 at -3 and +3 EV), flicker under 0.10 EV, nothing changed below the knee
- [ ] This rule-based shoulder becomes the baseline the learned shoulder (Step 9) must beat

### Step 6: fixes (weeks 2 to 7)

- [ ] Fallback that sees pumping: catch slow, steady flicker in a fill region; check on 04 (target under 0.10 stop)
- [ ] Stripe check: the release check finds horizontal stripes in a fill
- [ ] Find and fix the purple blotches in 09V's doorway on the analytic BT.1886 route
- [ ] Resolve mask: a second (matte) input in Resolve, or document Resolve's own window and matte
- [ ] Keep super-whites: finish in 1.5 (decided 30 Nov 2026; no 1.3.4): Windows validation on a Rec.709 clip with codes 236-254, still and log exports, the switched-off controls, drop the experimental label (clip from Ahmed)
- [ ] Batch tab: one runner for both routes, presets, the sheet before starting (`docs/PLAN_1_4_BATCH.md` steps 1, 2, 4, 5)
- [ ] Click to pick a highlight area on the viewer, for the reconstruction and the fill
- [ ] Radiance (ComfyUI): port v5
- [ ] CI: run `release.yml` on every release PR
- [ ] Signing: SignPath for Windows; Apple Developer Program ($99 a year) for macOS (Ahmed)
- [ ] Checks owed on real machines: clean-PC install, the Mac on real hardware, Dolby Vision with Dolby's tools (Ahmed)

### Step 7: speed and ease without training (weeks 4 to 7)

- [x] AI fill speed with today's v5: fewer steps and FP8 on the check shots; keep the fastest setting that still passes the flicker and mask gates.
      Closed 5 Dec 2026 at **20 steps** (Ahmed, 1 Dec: 15 passed with no margin on stripes, 12 failed them;
      `reports/steps_test_1_5_2026-12-01_1818.txt`) plus the pipelined fill (2 Dec: same output; 04 7.9, 01V 9.1, 03V 6.6
      minutes). FP8 moved to Step 21 (5 Dec 2026): never built or tested
- [ ] Auto button, first version: Step 5's curve and shoulder, the route, AI fill by its own checks, a preset, the reason in one line
- [ ] OFX 1.5 colour management, so the host hands RUDRA the right input

### Step 8: build the training data (weeks 3 to 8, no GPU training)

- [ ] SDR paths through OCIO: ARRI K1S1, RED IPP2, Sony s709, ACES 1.x and 2.0, Resolve DRT, BT.2390, Hable, random grades; each checked against a known reference frame
- [ ] Damage stage: 8-bit H.264 and HEVC 4:2:0 at several bitrates, resizing, sharpening, ±2 EV
- [ ] Synthetic camera orbits through the HDRIs
- [ ] Pair generator that stores each pair's source, path and settings; the full pair set
- [ ] Gate: a data report with hours, shots, cameras, curves and content (skies, lamps, windows, faces, night)
- [ ] Optional: release Part A as a 1.4 or 1.3.3 interim if it passes its gates (Ahmed)

## Part B: training, last (weeks 8 to 16)

Starts only when Step 8's data report passes. Train at night; keep the GPU free during other runs (AGENTS.md).

### Step 9: learned shoulder and Source: Auto (weeks 8 to 10)

- [x] Register the experiment in `configs/experiments/` before training
- [x] Baselines on the held-out set: analytic BT.1886, the fixed shoulder, Step 5's rule-based shoulder
- [x] Train the small network: knee, slope, peak and the source curve, one answer per shot
- [x] Gate: beats the fixed shoulder in PU21-PSNR at -3 and +3 EV and nothing changed below the knee: both met; flicker under 0.10 EV was not measured, so the gate is not claimed as passed. Level on real footage: closed 30 Nov
- [ ] ~~Engine (C++) and app: the learned shoulder replaces the rule in Source: Auto; the rule stays as the fallback~~ Dropped 30 Nov: the fixed shoulder stays

### Step 10: the time-aware residual model (weeks 10 to 15)

**Closed, not in 1.5:** trained and scored against its frozen tests; it failed its gate (release notes, What is not in 1.5). The open items below were not done and are not part of the 1.5 sequence.

- [x] Register the experiment before training (`configs/experiments/step10_time_aware_residual_1_5.json`, 30 Nov 2026)
- [ ] Baselines on the held-out set and HDRTV1K: analytic, Step 9's shoulder, today's learned ACES 2.0 route
- [ ] Model: a gain in log space above the knee only, conditioned on the Step 9 curve
- [ ] Time: a window of about 5 frames, or the previous output warped by optical flow
- [ ] Losses: PU21 and HDR-VDP, F2F and t-LPIPS, a penalty on any change below the knee
- [ ] Smoke run, then the full run
- [ ] Gate: beats analytic and Step 9 on held-out PU21-PSNR and ColorVideoVDP; flicker under 0.10 EV on all ten check shots (02V's 0.118 fixed); at least half the 14.66 dB HDRTV1K gap closed
- [ ] Export to the engine; measure speed on a mid-range GPU
- [ ] App and OFX: the new route for everyday SDR; ACES 2.0 route kept for ACES-made SDR; per-region fallback wired in; tried in Resolve and Nuke (Ahmed)

### Step 11: AI fill v6 (weeks 11 to 16, alongside Step 10)

**Closed, not in 1.5:** the 8-step distillation was trained and was no closer to v5's 20-step result than v5 at 8 steps, so AI fill stays v5 at 20 steps (release notes). The open items below were not done and are not part of the 1.5 sequence.

- [x] Register v6 before training (`configs/experiments/step11_ai_fill_v6_1_5.json`, 30 Nov 2026)
- [ ] Train v6 in ACEScct, mask-limited, per-region fallback kept; mirrored pre-roll for frame 1; covers saturated regions; replaces v4's region re-render
- [ ] Distil 30 steps to about 8, on top of Step 7's FP8
- [ ] Auto mask: fill only where Step 10's model has nothing to work with
- [ ] Gate: 5 min or less per shot, flicker under 0.10 EV (04 fixed), no pixels changed outside the mask, closer to the held-out truth than no fill
- [ ] Publish the v6 LoRA on Hugging Face (Ahmed); app, OFX and Radiance use v6

## Part S: stunning HDR (added 2 Dec 2026)

RUDRA's own approach made stunning: keep the grade, rebuild the light the SDR threw away, show what changed. Each step
is registered in `configs/experiments/` with its gate before it is built; the rules above hold (the lock below the knee,
same input same output, steady over time). Held-out truth is the Step 10 frozen set (`configs/compare_set_step10.json`:
Meridian gated, the camera moves reported); flicker is measured on the ten check shots and D:\v02\04. Rules and any
model are tuned on the training pairs' train and val splits only. A step that fails its gate does not ship; 1.5 keeps
what it had.

### Step 13: lamps glow, white surfaces stay (CPU; a small model on the GPU only if rules miss the gate)

- [x] Register: the near-white areas sorted into light (lamps, sun, speculars) and surface (paper, walls, shirts); the
      1.5 shoulder steered by that map, light lifted further and surfaces kept near the grade's white
      (`configs/experiments/step13_light_surface_1_5.json`, 2 Dec 2026)
- [x] Study: labels from the HDR truth (true level against the SDR white), rules first (size, falloff, contrast with the
      surround, saturation); a tiny model only if the rules miss the gate (4 Dec: the rules miss, a constant beats
      them; the small model registered by amendment before training)
- [x] ~~Engine: the class map and the steered shoulder in core, deterministic, smoothed over time; tests~~ not built:
      the small model missed its val trigger (5 Dec 2026)
- [x] ~~Gate: PU21-PSNR at -3 EV inside the near-white areas better than the shoulder (Meridian, bootstrap over shots);
      surfaces no further from the truth than with the shoulder; below the knee unchanged; flicker 0.10 EV or less~~
      not run: val +0.16 dB (interval -0.33 to +0.66) against the +0.3 dB trigger. **Not in 1.5:** closed on
      5 Dec 2026, the fixed BT.1886 shoulder stays (result_2026_12_05)

### Step 14: colour kept in highlights (CPU)

- [ ] Register: the lift keeps hue and saturation; bright saturated highlights (sunsets, neon, fire, tail lights) may
      reach into P3, nothing else moves
- [ ] Engine and tests
- [ ] Gate: colour error against the truth inside the highlights (ICtCp) lower than the shoulder's; mid-tones and skin
      unchanged; no pixel outside P3

### Step 15: clean skies (CPU)

- [ ] Register: debanding and compression clean-up before the expansion, steady over time, on by default when Check
      compression finds a lossy source
- [ ] Engine and tests
- [ ] Gate: banding in the HDR (CAMBI) lower on the check shots and on compressed copies of truth clips; detail kept
      (PU21 at -3 and +3 EV no more than 0.1 dB worse on the frozen frames); flicker unchanged

### Step 16: the source curve detected and undone exactly (CPU; a small classifier on the GPU only if needed)

- [ ] Licence check of each look's maths (ARRI, Sony, RED Rec.709 transforms, ACES SDR, Resolve's tone mapping)
- [ ] Register: a library of exact inverses and a per-shot detector that shows its reason and falls back to the
      shoulder when unsure
- [ ] Engine, Source: Auto, tests
- [ ] Gate: the right look found on held-out renders through each look (with codec damage); PU21 better than the
      shoulder on those renders; never worse than the shoulder on real footage (Meridian)

### Step 17: AI fill only where nothing is left (GPU)

- [ ] Register: the fill limited to fully blown areas, adding detail on the analytic level, not brightness; Auto turns
      it on per shot only when its own checks pass; the map of what it painted as today
- [ ] Code and tests; fills on the check shots and the truth frames (Ahmed, GPU)
- [ ] Gate: as AI fill v6's (flicker, nothing outside the mask, closer to the truth than no fill on Meridian)

### Step 18: show it at its best (CPU)

- [ ] Presets per screen: HDR TV at 1,000 nits (HDR10), iPhone and YouTube (HLG), the ACES master for the colourist
- [ ] Viewer: side A can show the SDR at 100 nits, as it was graded
- [ ] Showcase clips for the website (Ahmed picks, Claude renders and checks them)

## Part M: models made right, in 1.5 (Ahmed, 5 Dec 2026)

Every fix and every new model goes into 1.5; nothing ships that fails a gate registered before training and scored on
real held-out footage. No training starts before Step 19 passes. Each training step is registered first, has a val
trigger, then its gate, and has the GPU to itself. 1.5's release (Step 12) comes after this part, so its date moves.

Every trained model tried for 1.5 is closed: Step 9 (learned shoulder, level), Step 10 (time-aware highlights, failed),
Step 11 (AI fill v6, no better than v5 at 8 steps), Step 13 (lamps against surfaces, failed val), Step 16 (source
curve detector, could not tell the curves apart), Step 17 (AI fill only on blown areas, failed A and B). They share
three causes, to fix before the next training run.

### What the six results have in common

1. **The SDR's curve decides the answer, and no model is given it.** The Meridian test frames are made from the HDR
   through eight curves (the fill gate's 145 frames: BT.2390 28, ACES 1 22, AgX 13, Hable 11, clip 8, camera log 8,
   ACES 2 7, Reinhard 2, plus 46 camera moves); the master assumes the BT.1886 shoulder. Step 16: the curve cannot
   be told from the picture. Step 13: a near-white area's truth over the shoulder runs from about -1.0 stop (ACES 1)
   to +1.4 (BT.2390). That spread is larger than any model's gain, so every interval is wide.
2. **Too little real footage.** 0.58 h from 2 named cameras (the Step 8 gate was lowered from 2 h and 5 cameras to
   pass). Step 9 gained only on the Poly Haven renders; Step 10 gained on Meridian but not on the moves; Step 13's val
   loss rose from step 1,000.
3. **Gates that can barely pass.** On Meridian the 95 % intervals are about +/-0.3 to 0.6 dB; the effects measured
   were 0.1 to 0.2 dB.

### Step 19: training data to 2 hours (CPU; downloads on Ahmed's PC)

Hours are the real running time of the footage, training splits only. Counted 5 Dec 2026: Nocturne 11.1 min (in
training), Sparks 3.8 and Chimera 3.5 (held, not yet in the mix), Sol Levante about 4 (anime, the only real SDR + HDR
pair; not held), Cosmos Laundromat about 12 (CG; not held), FXTD camera + camera moves about 13; Meridian 12.0 is the
test set and does not count. All of Netflix gets training to about 0.8 h; the rest has to come from other sources.

- [ ] Sparks and Chimera into the mix (`rudra_1_5_mix2`): shots, splits, pairs; the data report counts them
- [ ] The missing Netflix Open Content titles downloaded (`pipeline/fetch_netflix_open_1_5.py`, run on Ahmed's PC):
      Sol Levante's SDR + HDR pair (held out as the real-SDR test set) and Cosmos Laundromat
- [ ] <FXTD archive> (SetA, Set B, SETC): the originals listed (camera, format, length); Ahmed confirms the
      training rights per production; SetA stays held out
- [ ] Open sources: Blender Studio *Singularity* (CC BY 4.0), *Tears of Steel* (CC BY 3.0), more 4K sky HDRIs
- [ ] If still short: buy a dataset licensed for AI training (Ahmed)
- [ ] Gate: `configs/data_gate_1_5.json` back to 2 h and 5 cameras (training only); the data report passes

### Step 20: measure it right (CPU, no training)

- [ ] Curve-aware scoring: each Meridian frame also scored with the Source that matches the curve that made its SDR;
      v5, the shoulder and the closed models re-scored, so curve error and model error are measured apart
- [ ] Sol Levante's real SDR against its HDR as a test set (no SDR made by us)
- [ ] Each gate sized before training: from the expected gain and the test set's interval width, check it can pass

### Step 21: AI fill speed (GPU, no training)

- [ ] Profile the pipelined fill on the ten check shots (model, VAE, finishing, writing)
- [ ] Fast v5 mode: v5 at 8 Euler steps (it matched the trained v6 student, `step11_ai_fill_v6_1_5.json`
      result_2026_12_02 note_for_later). Own registration and gates: stripes 0.03 stop or less (12 UniPC steps
      already failed them), flicker under 0.10 EV, nothing changed outside the mask, Meridian against v5 at 20 steps
- [ ] FP8 only if the profile shows the transformer is the largest share; its own registration and the same gates

### Step 22: retrain with the fixes (GPU; after Steps 19 and 20)

- [ ] A highlight model that takes the curve as an input (the Source menu at run time; the successor to Steps 9, 10
      and 13), trained on the 2 h set; scored per curve with its own Source
- [ ] AI fill v6 again with a fixed recipe: several clips per optimiser step, a falling learning rate, an averaged
      copy of the weights, at least 32 dev clips, far more steps (the 2 Dec run: 496 steps in 10 h, about 6 h at a
      quarter speed with something else on the GPU; the dev gap swung 0.013 -> 0.059 -> 0.013); a val trigger
      against v5 at 8 Euler steps; the 5-minute gate only with the profile's numbers in hand

### Step 23: the app fixes still open (CPU)

- [ ] Clean compression and its detection scored on known encodes (levels picked against the truth; the clean
      against the 10-bit masters at +0 and +3 stops); report
- [ ] The master's own flicker above 0.10 stop on 01V, 02V, 03V, Porch and fire
- [ ] The shoulder's colour shift in bright saturated areas (03V +75 %, 04 +40 % against plain BT.1886), with a rule
      that leaves skin alone (Step 14 and its confirmation failed on skin only)
- [ ] The 09V specks left on the shoulder (about 119): the colour near clip
- [ ] The OFX mask in Resolve
- [ ] Clean installs on Windows, macOS and Linux; the checks on real machines (Ahmed)
- [ ] Step 18's showcase clips

### Step 24: reflections on glass in the desktop app, found automatically (CPU; a small model on the GPU if needed)

Today the reflection split (core/reflection.hpp, 4 Dec 2026) is in the Resolve / Nuke plug-in only, one frame at a time,
and acts only inside a Mask the colorist draws. Ahmed, 5 Dec 2026: in 1.5, in the desktop app, found automatically, no
mask needed. The engine's split stays; what is new is the detection. The brightness-based detector of the prototype is
not enough: on four shots without glass it took backlit fog and a fireball for reflections (34-81 % of the frame) and
missed real shop-window reflections (`D:\v03\reflection_survey\SURVEY.md`). With Reflection at 1 (the default) the
picture is the master bit for bit wherever the detector looks, so a wrong detection only shows when the user dims it.

- [ ] Footage (Ahmed): 10 or more real glass shots (watches, shop windows, phone screens, car paint, car windows; 8-bit
      and 10-bit; still and moving camera), each with a hand-drawn reflection matte for scoring only. Negatives: 001
      (fog), 003 (sky), 004 (fireball), 005 (sunlit trunk), the ten check shots, Meridian frames
- [ ] Training and val data without hand work: reflections composited onto real plates the way glass does it (added
      light, a layer that moves unlike the surface under it, Fresnel falloff), from HDRIs and plates, so Base and
      Specular are known exactly
- [ ] Register the detector and its gate before any code: a reflection test, not a brightness test: (a) motion: a layer
      moving unlike the surface it sits on; (b) structure under it continuous with the surroundings; (c) a small
      learned classifier on (a), (b) and the picture, only if (a) and (b) miss on val
- [ ] Engine: the detected region (soft, per shot, steady over time) feeds `separate_reflection_shot`; the Mask, where
      given, still overrides (add or remove), nothing more
- [ ] App: a Reflection panel (Reflection, Follows Exposure, Glass falloff, Show Picture / Base / Specular, Source bit
      depth), the detected reflection shown as an overlay, Shot mode from the shot the app holds (real pixels from the
      frames that saw the glass clear, the temporal filter), layers stored per shot so playback stays live; QC report:
      what the reflection fill drew
- [ ] Plug-in: the same automatic region (Mask optional), Shot mode through the fill store
- [ ] Gate: on held-out glass shots the detected region matches the hand mattes (registered recall and precision);
      on the negatives the region stays under a registered share of the frame (fog, fire, sky, lamps left alone); on
      the composites Base is closer to the known truth than the master; flicker 0.10 EV or less; Reflection at 1 is the
      master bit for bit; time per frame recorded. If detection fails, 1.5 ships the region from a Mask (plug-in) and
      a drawn window (app) instead

## Part C: proof and release (weeks 16 to 18)

### Step 27: Reflection keys in the desktop app (CPU, no training; registered and approved by Ahmed 10 Dec 2026)

On a moving shot the glass leaves a window drawn once. Keys for the window (X, Y, W, H, Angle, Edge) and Reflection only;
the shape, Follows Exposure, its falloff and Show stay one per shot (they describe the glass or the view, and keyed they
would only make flicker). No curve editor: straight lines between keys, the nearest key held outside them.

- [x] Core: `ReflectionKey`, `reflection_window_at`, `reflection_amount_at` (core/reflection.hpp)
- [x] Deliver: `ReflectionRequest.keys` in the request JSON ("keys", only when there are keys), read at the frame graded
      (`frame`, set where the grain's seed is: the viewer, MasterJob for stills, sequences and Batch, the movie export)
- [x] Engine: keys in the session (clamped, sorted, in undo) and the project (only when there are keys)
- [x] App: Add key / Remove key, previous and next key, Clear; once a shot has keys a change to the window or Reflection
      (a number, the slider, Draw) on any frame is a key there; the card and the dashed outline show the window on the
      frame on screen; diamonds on the timeline's ruler. A shot of one frame has no keys.
- [x] Gate (registered before code): a master at a frame whose key is 100 % is the plain master to the bit and one at a
      key of 0 % is not (ReflectionKeys.EachMasterOfASequenceTakesTheKeysAtItsFrame); half way between two keys the
      window is half way (ReflectionKeys.BetweenKeysTheWindowMovesInAStraightLineAndHoldsOutside,
      AppReflection.KeysMoveTheWindowThroughTheShot); keys survive the project and the request JSON; a shot without
      keys makes the masters it made before (every earlier Reflection test unchanged). **Met 10 Dec 2026** (Linux, Qt 6.4).
- The plug-in needs none of this: Resolve and Nuke keyframe every plug-in setting, and the Mask can be a tracked window.

### Step 12: prove it and release 1.5

- [ ] Auto button, final: for 1.5 the fixed BT.1886 shoulder, today's routes and v5 (Step 7's Auto); Step 9's shoulder, Step 10's route and v6 when they ship
- [x] ~~Budget and OK for uploads to the four competitors~~ dropped (Ahmed, 2 Dec 2026)
- [x] ~~Head-to-head against Ruby, Hyperion 2.5 and tools C and D~~ dropped (Ahmed, 2 Dec 2026)
- [ ] Part S (Steps 13 to 18) done or its failed steps left out
- [ ] Blind viewing at 1,000 nits: RUDRA's HDR against the SDR original (after the release: Ahmed, 4 Dec 2026)
- [ ] Update the paper with the results (after the release: Ahmed, 4 Dec 2026)
- [ ] Release notes, user guide, website, models on Hugging Face
- [ ] Netflix credit (CC BY 4.0, section 3) in the release notes and the model card for every shipped model trained on Netflix footage
- [ ] Branch release run green on all three, merge, tag `v1.5.0` (Ahmed)

If a Part B gate fails, 1.5 still ships with Part A's work and whatever passed: the fixed BT.1886 shoulder stands in for Step 9 (Step 5's rule did not beat it, and Step 9 closed as level), the current routes for Step 10, v5 at Step 7's speed for Step 11.
