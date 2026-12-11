# Step 26d, Experiment 2: region evidence along one coherent second motion (results, development data only)

**Outcome:** the method now leaves real footage alone, crowds included. It finds almost none of the reflection.
- **Specificity (met):** on all three real no-glass clips, 0.10–0.17 % of window pixels have C > 0.5 and the change is
  0.005–0.011 stop, inside the success measure (≤ 1 % and ≤ 0.02 stop) fixed before this experiment.
- **Recall (not met):** 2.8 % of the visible reflection on the composites and 0.03–0.5 % on real plates.

The probes below show why. The *layer image* that the evidence is computed from is dominated by background-alignment
residue, which is as large as most of the composites' reflections. The next step is the background registration, not
the evidence test.

- Code: `tools/step26d/layer_coherence.py`, settings version 11 (`summary.json` holds them and their hash).
- Tests: `tests/test_step26d_layer_coherence.py`. Five synthetic cases (grain, more grain, an opaque mover, a
  transparent layer, a crowd), all passing together with Experiment 1's four.
- Per-item JSON in `exp2/items/`, diagnostic sheets in `exp2/diag/`. Results of v9 and v10 are kept in `exp2/v9/` and
  `exp2/v10/`.

## Method (as run)

For each frame t, at half size:
1. **Observations.** Experiment 1's four classes per neighbour.
2. **Layer image.** S_t = Y_t − the second darkest *valid* (static or two-layer) observation aligned by the background
   motion (corner homography).
3. **Coherence per tile** (48 px, half-overlapping). S of frames t+g and t−g is brought onto t by the background's
   motion, for gaps g = 1 and 3. Anything tied to the background then sits at zero shift.
   - A tile counts only if a pair of phase-correlation peaks outside a 2.5 px disk are one constant motion (s+ ≈ −s−)
     with NCC ≥ 0.2, ramping to 1 at 0.45.
   - Inside an accepted tile, a pixel counts where the layer's motion explains S better than "tied to the background"
     does.
4. **Protection.** C2 is scaled down only where 'scene' observations, real movers, exceed 25 %.

How the version reached 11:
- v1–v9: fixes found on the synthetic tests only, before any dev data. The worst was comparing S across frames
  without first lining them up on the background, which let grain alone pass on 37 % of pixels.
- v10: two gaps, after the val composites showed the layer's shift falling outside the search radius.
- v11: 'invalid' observations no longer protect. A probe showed two superimposed layers make the flow fail its
  forward-backward check inside glass, so 14–18 % of observations there were invalid.

Every version's results are kept.

## Specificity: real footage without glass (26b forced on, as in Experiment 1)

Mean |Δlog2 Y| inside the centred window, with the share of pixels changed by more than 0.1 stop in brackets:

| Shot | 26b | Exp 1: 26b × C | **Exp 2: 26b × C2** | **Exp 2: own layer × C2** | C2 > 0.5 |
|---|---:|---:|---:|---:|---:|
| FoodMarket | 0.739 (75 %) | 0.023 (6 %) | **0.005** (1.3 %) | **0.005** (1.1 %) | 0.15 % |
| TunnelFlag | 1.578 (76 %) | 0.086 (28 %) | **0.007** (1.8 %) | **0.003** (0.8 %) | 0.10 % |
| SquareAndTimelapse (crowd) | 1.264 (75 %) | 0.147 (29 %) | **0.011** (3.2 %) | **0.009** (2.3 %) | 0.17 % |
| Composites without a pane (11) | 0.023 | 0.002 | **0.000** | **0.000** | 0.01 % |

On hybrids, change where the pane shows no visible reflection (26b, then own layer × C2): FoodMarket 1.172 → 0.006, TunnelFlag 1.890 → 0.005,
SquareAndTimelapse 1.526 → 0.007 and 1.760 → 0.010.

The crowd, which defeated per-pixel evidence, is left alone. What remains are a few small blobs on heads that move
coherently for a few frames (`diag/SquareAndTimelapse_t048.jpg`). 26b's figures differ slightly from Experiment 1's
because the frames at each end of a clip without both neighbours aren't measured.

## Recall: how much reflection it finds

| Footage | Master error | 26b | Exp 2: 26b × C2 | Exp 2: own × C2 | Visible reflection with C2 > 0.5 |
|---|---:|---:|---:|---:|---:|
| Composites (49 with a pane) | 0.540 | 0.416 (ratio 0.77) | 0.530 (0.98) | 0.531 (0.98) | 2.8 % |
| Hybrid FoodMarket | 1.478 | 1.212 | 1.470 | 1.472 | 0.25 % |
| Hybrid TunnelFlag | 0.370 | 1.030 (worse) | 0.368 | 0.368 | 0.03 % |
| Hybrid SquareAndTimelapse | 1.077 | 1.400 (worse) | 1.072 | 1.072 | 0.12 % |
| Hybrid SquareAndTimelapse, 2nd | 2.270 | 2.062 | 2.252 | 2.256 | 0.49 % |

Recall on the composites was 1.1 % (v9), 1.0 % (v10) and 2.8 % (v11). Experiment 1's per-pixel map found 24 %, but it
took the crowd for glass.

## Why recall is low (dev probes, `tmp/step26d/probe_comp2-4.py`)

1. **The tile test works where the reflection is strong.** In val_0003's pane, many tiles pick the right pair, about
   (−5.7, −2) and (+4.5, +2) px, with NCC 0.6–0.98.
2. **The layer image is dominated by background-alignment residue.** Over seven val composites:

   | | Share of a pixel's light |
   |---|---|
   | True reflection inside the visible area | median **2–5 %** in four of the seven clips; 18–27 % in val_0003, 0007, 0008 |
   | S outside any glass (alignment residue) | median 0.0–0.7 %, but **3–14 % on its top 10 %** (edges) |
   | S inside the visible reflection | median 0.3–8 %, a fraction of the true reflection |

   A weak reflection sits below the residue floor that the corner homography leaves. That floor is Experiment 1's
   0.057–0.059 stop of background misalignment, measured independently.
3. **The per-pixel gain**, which keeps the evidence off the scene, is what discards most of the rest. In val_0003 the
   visible area with C > 0.5 is 34 % without it and 8 % with it.

## What this establishes

1. **Pooling along one coherent second motion solves specificity.** Grain, opaque movers, thin structures under
   parallax and a dense crowd are all left alone, within the measure fixed beforehand.
2. **Recall is limited by the layer image, not by the evidence test.** Detecting a reflection that carries 2–5 % of a
   pixel's light requires the background to be aligned better than that, and today it isn't.
3. **Next: Experiment 2b, background registration.**
   - A dense refinement of the background motion, constrained to the background layer: per-region homographies, or
     flow on the valid-observation minimum composite.
   - Its aim is to bring the residue on edges well below 2 % of a pixel's light.
   - Then the per-pixel gain can be relaxed, while Experiment 2's specificity measure guards against regressions.
   - Recall should also be reported **by reflection strength**. Reflections under about 5 % of a pixel's light (0.07
     stop) may be acceptable to leave, by the brief's own principle that a little residual reflection is preferable to
     damaging the scene. That threshold has to be decided and registered before any final gate.

## Limitations

- Development data only: 60 composites, 3 real clips, 4 hybrids. No fire, water, foliage or real glass yet.
- Real clips measured every 4th frame. 26b was forced on for the real and hybrid rows.
- The diagnostic sheets' "protected share" panel shows scene + invalid. v11's protection uses scene only.
- Speed: Python, 2 cores, about 15–20 s per measured frame. No performance claim.
- Each figure comes from one run.
