# G02 reference clipping and matched shadow controls

**Keep the shipped rendering settings.** The shadow-only AgX adjustment failed its paired development test. The previous FIR flicker experiment remains separate. All figures below are measured on development material. No frozen scores or historical verdicts changed.

## Does HDR reference storage affect picture scores?

The [registered metadata audit](../configs/experiments/g02_dev_ceiling_1_5.json) covered 86 mix2 validation clips from 43 scenes, excluding Tears of Steel. [Seven clips](../reports/h0/g02_dev_ceiling.json) from five scenes had samples above the 1,000,000-nit storage ceiling in 63 of 774 frames. The maximum fraction was 0.00836% of channel samples in one frame. The ceiling uses corpus scaling and is unrelated to display or delivery peak.

The [reprojection check](../configs/experiments/g02_ceiling_effect_1_5.json) reproduced all 63 stored frames byte-for-byte at the decoded RGB code level. [Full precision minus historical fitted PU21](../reports/h0/g02_ceiling_effect.jsonl) showed two changes beyond 0.10 dB. Negative values mean storage made the original score look better.

| Scene and starting frame | −3 EV change, dB | Decision |
|---|---:|---|
| Cedar Bridge Sunset 1, 1000 | −0.93255 | Fail |
| Modern Buildings Night, 0 | −0.03129 | Within limit |
| Modern Buildings Night, 1000 | −0.34581 | Fail |
| Rocky Ridge Pure Sky, 0 | Unmeasured | No midtone fits |
| Rostock Arches, 1000 | −0.01127 | Within limit |
| Shanghai Bund, 0 | −0.04582 | Within limit |
| Shanghai Bund, 1000 | −0.01925 | Within limit |

All six measurable +3 EV changes were below 0.00011 dB in magnitude. Comparing full precision with float capped at the same ceiling isolated the effect of clipping. The corresponding −3 EV losses on Cedar Bridge and Modern Buildings Night were 0.93256 and 0.34581 dB. The affected +3 EV scores were insensitive to that cap. This is a reason to keep absolute highlight and clipping measurements separate from fitted PU21. No inference about the frozen set is warranted.

## White Studio matched controls

The [eight native renders](../configs/experiments/g02_shadow_factor_1_5.json) used the same nine poses and 4:2:0 video transport. The stored default reproduced the historical pixels exactly. The [measurements](../reports/h0/g02_shadow_factor.json) use 1,064,585 original shadow samples, without fitting exposure for the level error. Clean means the recorded pre-compression recipe rounded to 8 bits. Replay adds the recorded codec settings. The clean-to-stored alignment failure remains on record. The original PNG masks on modified sources support paired diagnostics only. They cannot establish stillness for those modified inputs.

| Input | Native curve | Shadow MAE, stops | Trail p95, stops | Fitted −3 / +3 EV, dB |
|---|---|---:|---:|---:|
| Stored | Default | 4.000 | 2.175 | 62.95 / 41.47 |
| Stored | AgX | 0.635 | 0.939 | 56.54 / 34.64 |
| Clean | Default | 3.590 | 1.965 | 69.89 / 46.35 |
| Clean | AgX | 0.739 | 0.971 | 55.84 / 33.87 |
| Replay | Default | 4.008 | 2.171 | 65.01 / 43.03 |
| Replay | AgX | 0.635 | 0.938 | 56.27 / 34.35 |
| Clean converted to Rec.709 | Default | 6.885 | 4.394 | 49.80 / 29.89 |
| Clean converted to Rec.709 | AgX | 0.098 | 0.527 | 59.17 / 37.49 |

The codec added 0.418 stop of mean signed darkening, about 10.5% of the stored default discrepancy. The majority hypothesis failed. The transfer-only change failed level, motion, picture and shadow checks. The AgX switch failed both PU limits on all three registered comparisons. It changed signed error from −4.000 to +0.635 stop on the stored source. The combination in the final row was diagnostic only. Its fixed-mask p95 was 0.291 stop. No curve selection rule follows from this shot.

## Shadow-only adjustment

The [registered blend](../configs/experiments/g02_agx_toe_1_5.json) applied the AgX luminance ratio to default RGB with a four-stop cap, fading out by code 128. The [results](../reports/h0/g02_agx_toe.jsonl) used the original inputs, a separate master per curve and no FIR. This experiment requires two native renders per source. It does not estimate shipping runtime.

| Clip | Shadow MAE, stops | Still p95, stops | PU21 change −3 / +3 EV, dB | Verdict |
|---|---:|---:|---:|---|
| White Studio | 4.000 → 0.734 | 0.118 → 0.118 | −6.54 / −6.97 | Fail |
| Rostock Arches | 2.347 → 0.764 | 0.013 → 0.009 | +5.92 / +13.36 | Pass |

Motion residual p95 improved on both and neither added a detected adjacent-bin reversal. White Studio still failed at 6,577 pairs. Both clips had previously been examined. These outcomes cannot validate automatic selection.

## Next engineering decision

Estimate 2–4 days to separate exposure-fit movement from true picture regression. Register a fixed baseline gain and unfitted luminance comparison alongside the original per-frame fit. Split changed shadows, transition and unchanged regions, and verify unchanged pixels stay identical. Retain original limits and failures. For future dev comparisons use separately versioned float references on affected clips, recording storage and fit coverage. Real locked-off footage remains necessary.

Raw JSON reports are local under the Git-ignored reports/h0 folder. Registrations and runners live under configs/experiments and tools/t3.
