# Step 26d, Experiment 1: motion-aware alignment and per-pixel confidence (results, development data only)

**Outcome: informative, not a pass.** The per-pixel, motion-aware confidence map protects scenes with *rigid* motion
well. It doesn't protect *non-rigid* motion (a dense crowd) or thin structures under parallax. It finds only a quarter
of the visible reflection. It is a necessary part of the design but not enough on its own. Experiment 2, evidence
pooled along one coherent second motion, is the next step, and the data below says why.

- Code: `tools/step26d/motion_confidence.py`, settings version 2 (SET hash in `summary.json`).
- Tests: `tests/test_step26d_motion_confidence.py`, 4 synthetic cases, all passing.
- Numbers: `reports/step26d/exp1/summary.json`, per-item JSON in `items/`, diagnostic sheets in `diag/`.
- Version 1's results are kept under `exp1/v1/`. v1 → v2 was one logic fix: a change that a dense flow explains with a
  sub-pixel shift was wrongly counted as two-layer evidence. Found on one dev diagnostic sheet.

## Data (development only; no test set or spent check shot used)

| Set | What |
|---|---|
| Composites | Step 24 val split: 60 clips (49 with a pane, 11 without), 9 frames each, 960 × 540, true Base known |
| Real, no glass | Netflix Open Content FoodMarket (market, people), SquareAndTimelapse (dense crowd, timelapse), TunnelFlag (camera moving through a tunnel of thin bars, a flag): 96 frames at 960 × 540, confidence measured on every 4th frame |
| Hybrids | The same three real plates with a synthetic reflection (Step 24's pane model; reflected scene from a train-split Poly Haven HDRI, drifting), true Base = the real plate. One per clip, two for SquareAndTimelapse |

On all three real clips, Step 26b's shot check would have switched itself off: median ECC under 0.8. To measure the
estimator, it was forced on, as 26c's dev harness did (`b26_f`). That makes the real and hybrid "26b" rows a stress
test of the estimator, not of Step 26b as shipped.

## 1. Which motion follows the background? (composites; error of the warped *true* Base, mean |Δlog2 Y|, stop)

| Estimator | Inside the pane | Outside |
|---|---:|---:|
| H_ecc (Step 26b's ECC homography) | 0.072 | 0.067 |
| **H_feat** (tracked corners, RANSAC homography) | **0.059** | **0.057** |
| F_dis (dense flow) | 0.116 | 0.071 |
| hybrid (F_dis where its forward-backward error is under 1 px, else H_feat) | 0.081 | 0.060 |

- Corner tracking is the best background motion, inside and outside the glass.
- Dense flow is the worst inside the pane: 2× H_feat. It latches onto the reflection, so it can't be the background
  model.

Share of window pixels whose change isn't explained beyond the shot's noise, on real footage (lower is better):

| Shot | H_ecc | H_feat | F_dis | hybrid classes (unexplained) |
|---|---:|---:|---:|---:|
| FoodMarket | 0.46 | 0.43 | 0.21 | 0.16 |
| SquareAndTimelapse | 0.55 | 0.54 | 0.40 | 0.34 |
| TunnelFlag | 0.69 | 0.57 | 0.55 | 0.41 |

On real footage no single global motion explains the scene: 43–57 % of pixels are unexplained even with the best
homography. This is direct evidence for the assessment's point that 26b's one global homography is the wrong model for
real shots. Dense flow explains a good deal more, which is what makes it useful for *protection*.

## 2. Does the confidence map stop changes where there is no glass?

S × C applies Step 26b's own S only where the confidence map allows. Mean |Δlog2 Y| inside the centred window, with
the share of window pixels changed by more than 0.1 stop in brackets:

| Footage | Step 26b | 26b × C | C > 0.5 in window |
|---|---:|---:|---:|
| Composites without a pane (11) | 0.024 | **0.002** | 5.0 % |
| FoodMarket (26b forced on) | 0.733 (75 %) | **0.023** (6 %) | 0.7 % |
| TunnelFlag (forced) | 1.574 (76 %) | 0.086 (28 %) | 1.0 % |
| SquareAndTimelapse (forced) | 1.239 (74 %) | 0.147 (29 %) | 13.1 % |

On hybrids, change where the pane holds no visible reflection:

| Hybrid | 26b | 26b × C |
|---|---:|---:|
| FoodMarket | 1.152 | 0.065 |
| TunnelFlag | 1.889 | 0.101 |
| SquareAndTimelapse | 1.503 | 0.329 |
| SquareAndTimelapse (2nd reflection) | 1.760 | 0.406 |

- **Rigid motion is protected.** The market's people are classed "scene" (one layer moving) and left alone: 0.733 →
  0.023.
- **Non-rigid motion isn't.** In the dense crowd, limbs, clothing and constant occlusion leave changes that no single
  motion explains, so they count as two-layer evidence (`diag/SquareAndTimelapse_t048.jpg`).
- **Thin bars under parallax aren't protected either** (`diag/TunnelFlag_t048.jpg`).
- C acts as a soft weight, so the gated change also leaks wherever 26b's S is huge and C is small but not zero:
  TunnelFlag has C > 0.5 on only 1 % of pixels, yet still changes by 0.086.

## 3. How much reflection does it keep?

| Footage | Master error | 26b | 26b × C | Visible reflection with C > 0.5 |
|---|---:|---:|---:|---:|
| Composites (49 with a pane) | 0.540 | 0.413 (ratio 0.76, 98 % improved) | 0.514 (ratio 0.95) | 24 % |
| Hybrid FoodMarket | 1.491 | 1.234 | 1.460 | 4 % |
| Hybrid TunnelFlag | 0.373 | 1.026 (worse) | 0.387 | 1.5 % |
| Hybrid SquareAndTimelapse | 1.087 | 1.405 (worse) | 1.063 | 13 % |
| Hybrid SquareAndTimelapse, 2nd | 2.279 | 2.074 | 2.227 | 14 % |

- Gating keeps 21 % of 26b's gain on the composites.
- On real plates, 26b's estimator (forced on) is *worse than doing nothing* on 2 of the 4 hybrids, because it removes the
  scene. Gated, it stays near the master.

Why recall is low, from class shares inside the visible reflection on five val clips (`tmp/step26d/probe_comp.py`):
- 70–90 % of observations are "static": after the background's motion, the change is within the noise at that pixel.
- A weak reflection's frame-to-frame change, *one pixel at a time*, can't be told from noise and sub-pixel
  misalignment.
- 26b reaches those pixels only through the minimum of 17 frames. That same accumulation erodes grain and movers on
  real footage.

## What this establishes

1. **Use H_feat for the background** (verified); dense flow only as a single-layer explainer.
2. **Per-pixel, per-observation evidence is a trade-off it can't win.** At settings that leave rigid scenes alone,
   it finds a quarter of the reflection, and it still mistakes crowds and thin-structure parallax for a second layer.
3. **What a transparent layer has that a crowd, fire or water doesn't** is a *coherent* second motion over a region.
   The residuals inside a region of glass are one image moving rigidly or smoothly. A crowd's residuals are many small
   motions, and fire's are none.

   Pooling evidence along one estimated second motion attacks both failures at once. It raises the signal for weak
   reflections and rejects non-rigid motion. That is **Experiment 2**. Its success measure, fixed now and before it is
   built: recall of the visible reflection at ≤ 1 % C > 0.5 on the real no-glass dev clips, plus ≤ 0.02 stop gated
   change on them.
4. **Hard decisions, not soft leakage.** C should decide, observation by observation, *which observations enter the
   Base estimate* (Stage C), rather than scale someone else's S.

## Limitations

- Development data only: 3 real clips, one hybrid each, 60 composites. No fire, water, foliage or real glass yet (see
  the assessment's data table).
- Confidence is measured on every 4th frame of the real clips; temporal stability is Experiment 5.
- Settings were chosen by reasoning before measuring: τ 3.5, forward-backward 1 px, motion 0.5 px, ramps 0.15–0.35 and
  0.25. They weren't tuned, and one logic fix (v1 → v2) was made on dev data.
- Speed: about 10–15 s per frame at 480 × 270 in Python on 2 CPU cores, with 16 neighbours. Far from production;
  nothing here is a performance claim.
- Decoding: real clips were decoded with ffmpeg 6.1 here, composites in the VM with ffmpeg 4.4.
- The real and hybrid figures are from one run each. They were not rerun for this report.
