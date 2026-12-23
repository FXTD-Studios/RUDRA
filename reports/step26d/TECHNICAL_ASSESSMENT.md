# Step 26d (the motion-aware "Reflection 26c"): technical assessment

11 Dec 2026, repo `feature/1.5` at 463e228 plus the uncommitted worktree. Written after reading the code, registrations
and reports of Steps 24, 26, 26b and 26c, and after re-running Step 26b's own code (below).

**Naming.** `Step 26c` already exists. It is the "quiet" variant, registered and scored once today:
`configs/experiments/step26c_reflection_shot_quiet_1_5.json`, `tools/step26c_reflection_shot.py`, `reports/step26c/`.
It got a FAIL on its new V4. This work is therefore **Step 26d**: `tools/step26d/`, `reports/step26d/`, and
`configs/experiments/step26d_*` when it registers. Nothing from Step 24, 26, 26b or 26c is changed.

## What ships, what is experimental, what is authoritative

| | Where | Status |
|---|---|---|
| Shipped split (Step 24 era) | `native/core/src/reflection.cpp`, `app/reflection_panel.cpp`, OFX mask | Shipped as **Experimental**. It works frame by frame inside a region the user draws. It failed its manual-region gate on 6 Dec |
| Automatic detection (Step 24 cues, small U-Net) | `tools/step24_*` | Missed its targets (val recall 0.53, precision 0.64), so it was **not shipped** |
| Step 26, 26b, 26c | `tools/step26*_reflection_shot.py` | **Research prototypes**. None ported. 26: FAIL. 26b: GOOD. 26c: FAIL |
| Authoritative tests | Each step's registration and frozen recipe file (SHA-256); `tools/step10_flicker.Meter` for V3; `configs/compare_set_reflection_1_5.json` (16 real glass shots and 4 negatives, hand mattes) | The real-glass set is frozen, never scored, "kept unscored for 1.6". It is the only real-glass ground truth there is |

## Independent check of the Step 26b baseline (reproduced, not taken from the reports)

I ran `tools/step26d/verify_26b.py` with 26b's own functions and settings. 26b's frozen cache was not reused.

- **V1/V2 on 26b's frozen test composites** (SHA-256 7119f86a… checked): Base/master error ratio **0.885**, Base closer
  on **74.4 %** of 43 clips, 95 % CI **[−0.097, −0.044]**, no-pane change **0.012 stop** (16 clips). Every figure
  matches the registration to its last digit.
- **Real check shots, no glass, 26b at full strength:**

| Shot | 26b on? | Mean change, stop | Window pixels changed > 0.1 stop | Reported |
|---|---|---:|---:|---|
| 01V | on | 0.080 | 26 % | 0.080 / 26 % |
| 07V | on | 0.096 | 20 % | 0.096 / 20 % |
| 04V | on | 0.125 | 27 % | 0.125 / 27 % |
| 09V | on | 0.136 | 25 % | 0.136 / 25 % |
| testwindow | on | 0.228 | 60 % | 0.228 / 60 % |
| Porch | on | 0.330 | 40 % | 0.330 / 41 % |
| 02V | on | 0.345 | 52 % | 0.345 / 52 % |
| fire | on | 0.583 | 50 % | 0.583 / 50 % |
| 03V | off (ECC 0.348) | 0 | 0 | off |
| water | off (ECC 0.505) | 0 | 0 | off |

All eight reproduce. The decode here used ffmpeg 6.1, while the original run used the VM's 4.4. The figures still
agree, and only Porch differs, by 1 point of share.

## 1. How Step 24 works

The shipped split works on **one frame**, inside a user region. It takes the smooth lower envelope of the master above a
floor as the reflection S, and outputs `Base = master − S`. Where the codes can't hold the contrast, it synthesises a
continuation and marks it as `generated`.
- It has no temporal information. A bright wall behind the glass looks exactly like a reflection to it.
- Its gate on the composites: Base was **worse** than the master, 0.841 against 0.510 stop. It changed glass-less
  windows by 0.546 stop and flickered on 6 of 10 check shots.
- Its automatic-detection cues used two dense flows, on band-pass and low-pass. That cue alone separated pane from
  non-pane pixels only weakly (AUC 0.64).

## 2. What Step 26 improved

It went from one frame to the **whole shot**, built on two physical assumptions: a reflection only adds light, and it
moves unlike the scene behind the glass.
- Neighbours t±r are aligned onto t with one global ECC homography.
- Base is the q-th darkest of the aligned stack (never above frame t), and S = I − Base.
- On composites this was much better: 0.369 against 0.540, closer on 94 %, no-pane change 0.044.

## 3. Why Step 26 failed temporal stability

V3 failed on 3 of 10 shots (02V, 03V, water) at amount 0.5. At still, bright pixels, "the darkest of the aligned
neighbours" changes whenever a frame enters or leaves the sliding window and doesn't line up there (parallax, water, a
flag). The output pulses where the source is steady. Dropping badly aligned neighbours made this worse, because fewer
samples give a less stable minimum.

## 4. What Step 26b changed

- A per-frame sliding window (radius 8).
- Neighbour checks: pair ECC ≥ 0.5, and the shot's median ECC must be ≥ 0.8.
- The second darkest frame instead of the darkest.
- **Hold-Base**: where the codes moved by 2 or less since the last frame, Base is held.
- One 8-bit code step subtracted from S.

V3 passed on 10 of 10 and V2 stayed at 0.012. V1 weakened to a ratio of 0.885, so the grade was GOOD, not VERY GOOD.

## 5. Why Step 26b still changes real footage without glass

Measured above: 0.08 to 0.58 stop on the 8 shots it runs on. There are three mechanisms. The first two are 26c's dev
diagnosis, confirmed here. The third is mine.

1. **Order-statistic bias on noise.** For n noisy samples of the same value, the second smallest sits about 1.4σ below
   their mean when n = 17. Every pixel therefore gets a positive "reflection" made of grain. In stops this is largest
   in the shadows (BarScene, DinnerScene in 26c's dev set). 26b's one-code-step margin is far below grain.
2. **The model breaks wherever the scene isn't one rigid plane.** The estimator assumes the transmitted scene at x is
   the same in every aligned frame. One homography makes that true only for a plane under pure camera motion.
   - People, a flag, water, fire, foliage, parallax and changes in light all violate it.
   - The darkest aligned observation is then *another object*, and S becomes scene content. An opaque mover leaves an
     S that is the background's detail in reverse; 26c measured a correlation of −0.31 on TunnelFlag.
3. **Protection is decided at the wrong level.** The shot check (median ECC) and the pair check (ECC ≥ 0.5) are
   global. fire has a median ECC of 0.900 and Porch 0.985, both "aligned", yet large local regions of each aren't. A
   global score can't protect a local region.

   Hold-Base makes this worse where it is meant to help. It freezes a Base computed from a wrong observation for as
   long as the source stays still: a stale texture.

26c added a noise floor (6 × the noise measured outside the window) and an anti-correlation occlusion weight.
- Real-window changes fell 2–4× but still failed V4 on 5 of 8 shots: fire 0.342, testwindow 0.141, Porch 0.139.
- The removal on composites fell too: ratio 0.933.
- Both of 26c's fixes are per-pixel *corrections* to an estimator that is still wrong wherever the scene moves. They
  aren't a model of when the estimator is valid.

## 6. What must change in the architecture (not in the parameters)

1. **Validity per observation, not per shot.** Each neighbour k at each pixel x is one observation that is either
   valid or not, decided locally. Global ECC can't protect a local mover.
2. **Explain with one layer first.** A change that one reliable motion explains (dense flow passing a forward-backward
   check) is the scene: a mover, parallax or a flag. It is never reflection evidence. Only a change that no single
   reliable motion explains, *and* that the background's motion doesn't explain, can be a second layer.
3. **Noise-calibrated statistics instead of raw order statistics.** Estimate Base as a robust location over the valid
   observations, with the shot's own measured noise. Don't take the 2nd darkest, which is biased low by
   construction.
4. **Make identifiability explicit.**
   - From one viewpoint over time, only T·B (what is seen through the glass) and the *time-varying part* of R can be
     identified.
   - A reflection that stays still relative to the background can't be separated from it, and must be preserved.
   - T alone isn't identifiable without an assumption such as known glass tint, so "Base" means T·B.
   - The output must say which pixels it could and could not decide.
5. **Pool evidence across space and time.** A weak reflection's frame-to-frame change is below the noise at a single
   pixel (Experiment 1 below). A reflection is spatially coherent and moves coherently; grain isn't and doesn't. Per-pixel
   decisions trade recall against safety. Pooled evidence over a region, along the reflection's own motion, is the
   way to get both.
6. **The evaluation has to change too.**
   - The composites are 9-frame camera moves inside a panorama: one homography aligns them exactly, and nothing else
     moves. That is why V2 (0.012) said nothing about real footage.
   - V3's meter only counts still pixels at codes ≥ 250, so it can't see flicker in mid-tones.
   - A gate needs real no-glass footage with movers, fire, water and foliage, plus real paired glass/no-glass captures.

## Data available for development, and what has been spent

| Data | Use from now on |
|---|---|
| Step 24 composites: train (400), val (60) | Development: tuned on by 24, 26, 26b and 26c |
| Netflix Open Content: FoodMarket, SquareAndTimelapse, TunnelFlag (D:/video/open; 26c also used BarScene, DinnerScene, ToddlerFountain, which aren't on this machine) | Development only: real, no glass |
| The 10 check shots, D:/video | **Spent as a test set.** 26b's V3 and 26c's V3/V4 scored them, and 26b's change was measured on them. 26d may only report on them as informational |
| 26b's and 26c's frozen test composites | Spent (scored once each) |
| Real-glass set, 16 glass and 4 negative shots with hand mattes | **Untouched.** Kept for 26d's final evaluation |
| Fire, water, smoke, foliage, night, tinted glass, multi-layer, paired glass/no-glass captures | **Not available.** A real negative set and a paired set must be shot or sourced before any final gate (see the plan) |
