# Step 26d: architecture and experiment plan (proposal)

Status: **proposal**. Only Experiment 1 is implemented (`tools/step26d/motion_confidence.py`; its results are in
`RESULTS_EXP1.md`). Every number below that isn't from Experiment 1 is a target, not a result.

Principle: **remove the reflection without removing the scene.** A pixel with insufficient evidence is returned
unchanged.

## Image model and what can be identified

Per frame t, in scene-linear RGB (the app's read of the SDR, BT.709 primaries, diffuse white 1.0):

    I_t(x) = T(x)·B_t(x) + R_t(x)        T: transmission (≤ 1, may be tinted)   B: scene behind   R: reflected light ≥ 0

From one viewpoint over time:

| Quantity | Identifiable? |
|---|---|
| **T·B**, what is seen through the glass | Yes, where B's motion is known and enough valid observations show R changing. This is what "Base" means. |
| T by itself | No, without an assumption such as a known glass tint. Not attempted; output stays T·B. |
| The time-varying part of R | Yes, in the same places. |
| A part of R that doesn't move relative to B | No. It is indistinguishable from B and is preserved. |
| R under an opaque mover, or under fire, water or smoke | No: B itself changes there. Preserved. |

The output carries a per-pixel *decided* mask. "Couldn't decide" is a reportable outcome, never a silent fallback.

## Pipeline (five stages; A and B are Experiment 1)

```text
frames ──► A. motion & geometry ──► B. per-observation validity & confidence ──► C. robust Base estimate
                                                                                     │
                     E. temporal consistency ◄── D. confidence-guided restore ◄──────┘
```

**A. Motion and geometry** (implemented). All at half size (480 × 270 for a 960-wide analysis), for every neighbour k of
t within radius r:
- background motion `H_bg`: a homography from tracked corners (Shi-Tomasi + pyramidal LK both ways, RANSAC). In
  Experiment 1 it followed the true background better than 26b's ECC homography.
- a single-layer dense motion `F`: DIS flow t→k and k→t, with forward-backward error `e_fb`.
- not used as the background motion: dense flow. Inside glass it latches onto the reflection (Experiment 1: 2× the
  background misalignment of `H_bg` inside panes).
- next: a local planar refinement of `H_bg` per region, for parallax.

**B. Validity and confidence** (implemented, per pixel). Each observation (k, x) falls into exactly one class:

| Class | Rule (z = smoothed change ÷ the shot's noise at that brightness) | Effect |
|---|---|---|
| static | z under `H_bg` ≤ τ, or one reliable `F` explains it within 0.5 px of `H_bg` | none: consistent with Base |
| scene | not static; `F` reliable (e_fb < 1 px), explains it (z_F ≤ τ), and moves > 0.5 px from `H_bg` | **protect**: one layer moving |
| invalid | outside the frame, or `F` unreliable | **protect**: occlusion, fire, flow failure |
| two-layer | reliable `F`, yet neither `F` nor `H_bg` explains it | **evidence** |

`C = ramp(two-layer share) × (1 − ramp(protected share))`, smoothed.

The noise curve is measured per shot from nearest-neighbour pairs where `F` and `H_bg` agree.

Next (Experiment 2), **pooled evidence**: the residual field inside a region should be explainable as *one* coherently
moving layer. Its motion is estimated on the residuals themselves, and the evidence is scored along that motion.
- This raises the signal-to-noise ratio for weak reflections, which per-pixel tests can't reach (Experiment 1 recall
  0.24).
- It also rejects fire and water, which have no coherent second motion.

**C. Base estimate.** Over the *valid* observations only (static and two-layer; scene and invalid excluded), aligned by
`H_bg`. Candidates to compare in Experiment 3:
1. 26b's second darkest (the baseline);
2. temporal median;
3. a noise-aware lower location: the mean of observations within κσ of the lowest valid cluster, which removes the
   order-statistic bias;
4. a motion-compensated two-layer fit: R aligned by its own pooled motion and B by `H_bg`, solved by robust least
   squares in linear light per region.

All in linear RGB, with the luminance decision applied to all three channels jointly. No independent per-channel
clipping.

**D. Restore.** `out = I − C · Ŝ`, where Ŝ = I − B̂, clipped to [0, I]. Pixels with C = 0 are bit-exact to the source.
No AI stage unless Experiment 6's entry condition is met.

**E. Temporal.** C and B̂ are filtered along `H_bg`-compensated trajectories, with change detection that resets the
filter on legitimate scene change. There is no hold-Base: it is replaced by trajectory filtering, which can't freeze a
stale value under a mover because movers are invalid observations.

## Experiments (in order; each registered, with its settings, before it is run on anything but dev data)

| # | Question | Dev data | Measured |
|---|---|---|---|
| 1 ✔ | Which motion estimate follows the background? Does per-pixel confidence stop changes on real no-glass footage? | val composites; 3 Netflix clips; those clips with a synthetic reflection | base alignment error; unexplained share; C recall/false-positive rate; 26b's S kept by C |
| 2 | Does evidence pooled along a coherent second motion raise recall without losing specificity? | same | recall at a fixed false-positive rate (≤ 1 % of window pixels on real no-glass) |
| 3 | Which Base estimator? | same | error ratio on composites and hybrids; no-glass change; bias on grain-only synthetic shots |
| 4 | Is linear-RGB decomposition, with T·B made explicit, consistent? | same | Base error per channel; hue shift in Base; scene preservation outside R |
| 5 | Is it temporally stable? | same + the step10 meter extended to all pixels | p95 flicker per class of pixel against 26b |
| 6 | Only if 2–5 leave a limit that time can't solve: a small restoration net, inside C > 0 only | licensed data only | hallucination checks; temporal consistency |

## Evaluation suite to build before any final gate

- **Real no-glass negatives (mandatory).** At least 24 shots: movers, crowds, vehicles, fire, water, foliage, smoke,
  night, changing light, a handheld camera, parallax. None from the spent check shots.
  Source candidates: the user's own footage, Netflix Open Content (BarScene, DinnerScene, ToddlerFountain, Narrator,
  and others), and the Xiph derf collection. Licences are recorded per shot.
- **Real glass shots.** The frozen 16 + 4 real-glass set (hand mattes) is kept for the final test. A new development
  set of real glass footage is needed. It is the gap 26c named.
- **Paired captures.** Through glass and without it, same camera position and exposure; misregistration is recorded.
  These are used qualitatively unless they are registered to within a pixel.
- **Hybrids.** Real plates (the negatives' dev split) with synthetic reflections: removal and preservation measured on
  real motion and grain.
- **Splits.** Development, validation and test by *scene*, with no scene in two splits. Recipes and source hashes are
  frozen before scoring.

## Gates, as proposed for the registration (fixed before final testing)

| Gate | Proposal |
|---|---|
| V1 | Composites and hybrids: Base/master error ratio ≤ 0.70, ≥ 70 % of clips improved, 95 % CI upper end < 0 |
| V2 | Real no-glass test shots: per shot, mean \|Δlog2 Y\| and the share of pixels > 0.1 stop must stay under a threshold set from the footage's own noise floor. That floor is the change between two encodes, or between a shot and itself shifted by one frame, measured on dev shots **before** the test set is touched. Plus RGB, edge and texture checks |
| V3 | p95 flicker ≤ 0.10 stop and no more than the master's + 0.01, on all pixels (not only clipped still ones) |
| V4 | Structure: on hybrids, edge and texture energy of Base against the true plate, outside R and on movers |
| V5 | Coverage: share of eligible shots and frames actually processed (C > 0 on more than a set share of R's visible area), fixed in advance. A method that switches itself off can't pass |

## Working rules kept

Dev data only until registration. Each test set is scored once. No gate is changed after scores are seen. No AI model
unless Experiment 6's condition is met. Nothing in the app changes until a port passes the same gates.
