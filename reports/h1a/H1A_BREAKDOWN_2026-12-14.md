# H1a: where B0 v2 loses its highlight score (14 Dec 2026)

Gap G01. Descriptive only: this reads B0 v2's stored per-clip scores (G:/datasets/b0_1_5_v2/b0_scores.jsonl, 190 of
192 test clips scored) and each clip's first-frame meta JSON (the SDR look that made it). Nothing was rendered or
scored again. Tool: `tools/h1a/breakdown.py`; tables: `h1a_tables.md`; per-clip rows: `h1a_rows.jsonl`.

**These are BM1 test-set numbers.** They say where to look. No curve, threshold or model may be tuned on them. Any
fix is developed on dev data, registered, then scored once on the test set.

## What "+3 EV" measures here

`tools/b0/run.py` fits one exposure on SDR codes 40–110, then scores luminance PU21-PSNR at −3 and +3 EV
(`tools/step9_baselines.py`). PU21 is fed relative values (1.0 = 203 nits), so at +3 EV diffuse white sits near 8 on
PU21's scale and bright regions dominate the error. At −3 EV the shadows sit near PU21's floor. Both scores move
together: correlation 0.92 across clips. So +3 EV is a highlight-weighted reading, but not a pure one. I've noted this
rather than changed it: the scorer is the registered Step 9–17 one.

## Findings (measured on B0 v2)

**1. How much of the source is clipped is the strongest single factor.** It explains 26 % of the clip-to-clip spread
on its own. Each tenfold rise in clipped area costs about 3.4 dB at +3 EV, with the SDR look and sky/environment held
fixed.

| source clipped area | clips | +3 EV mean | −3 EV mean |
|---|---|---|---|
| under 0.05 % | 118 | 42.1 | 66.4 |
| 0.05–0.2 % | 17 | 36.9 | 55.0 |
| 0.2–1 % | 17 | 35.3 | 51.1 |
| 1–5 % | 20 | 33.4 | 47.9 |
| 5 % and over | 18 | 29.6 | 45.7 |

This is information the SDR doesn't hold. Getting it back means extrapolating. Any detail added there is estimated or
generated, not recovered.

**2. The SDR look matters as much, and it is a curve mismatch, not lost information.** B0 inverts every clip with the
app's default Source (the BT.1886 shoulder), whatever look made it. With clipping and sky/environment held fixed, the
look moves +3 EV by up to 10.6 dB. Among environment clips with almost nothing clipped (under 0.05 %):

| SDR look | clips | +3 EV mean |
|---|---|---|
| AgX | 6 | 35.1 |
| ACES 1 | 32 | 36.5 |
| camera log + LUT | 19 | 38.5 |
| Hable | 9 | 45.0 |
| BT.2390 | 17 | 46.0 |
| Reinhard | 6 | 46.1 |
| hard clip | 3 | 50.3 |

The three looks that compress highlights hardest (AgX, ACES 1, camera log) score about 8–11 dB below the gentle ones,
on clips where the SDR clipped almost nothing. ACES 1 is also the most common look in the set (48 of 190 clips).

**3. Codec, bit rate, grade and render exposure are small effects.** They are within about 3 dB, and none goes the
same way at every step. Compression is not the main cause.

**4. Look, clipping and sky/environment together explain 53 % of the spread.** The rest is per-scene content not
captured here (highlight size and shape, texture).

Worst clips: the worst ten sit between 21.4 and 26.9 dB. Six of them have a lot clipped (13–51 %) and one has 1.4 %.
The other three have almost nothing clipped (0.15 % or less) and use the camera-log or ACES 1 look.

## What the evidence says about the cause

| Hypothesis from the brief | Evidence here | Verdict |
|---|---|---|
| Wrong curve for the SDR look | Up to 10.6 dB between looks on clips with nothing clipped | **Main recoverable cause** (measured) |
| Information lost above clip | −3.4 dB per decade of clipped area | **Main unrecoverable cause** (measured) |
| Compression / bit depth | Within about 3 dB, not monotonic | Minor |
| Learned route, model or training data | Not tested: B0 is analytic only | Open |
| Colour-space transform | Not tested here | Open |

Earlier attempts, read rather than repeated:
- **Step 16 curve detector:** failed.
- **Row 24a, Reinhard as the default:** won highlights, lost mid-tones.
- **Row 17a, exact ACES 1.3 inverse:** failed.
- **Row 22, highlight model with the curve as input:** failed.
- **Row 72, Auto picks Reinhard per shot:** passed, but it runs in the app only, so B0 (CLI) never used it.
- **Row 45:** a narrower 3-family detector, still to build.

## Proposed next step (H1b, needs registration and approval)

Find out how much of the look gap is reachable before building anything:

1. **Oracle on dev clips (not BM1 test).** For each dev clip of the mix2 corpus, invert with each Source curve RUDRA
   ships, and record the best curve per look. This is the ceiling a perfect curve picker could reach. If ACES 1, AgX
   and camera log stay far behind even with the best shipped curve, the gap is in the curve family. Then the fix is
   an inverse made for those looks, not a picker.
2. **What users get.** Run the app's Auto pick (row 72) through the same scorer on dev, since B0 measured the CLI
   default.
3. **Only then** register a candidate (a picker, or new inverse families) with its test, and score it once on BM1.

H1 (the GPU retrain) stays conditional on the head-to-head, as decided.
