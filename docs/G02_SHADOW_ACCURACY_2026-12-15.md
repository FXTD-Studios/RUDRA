# G02 shadow accuracy and motion, 15 December 2026

Development diagnosis only. Keep the shipped hold and the original failed release gate. The short FIR remains offline. The [previous pilot](G02_H8_PICTURE_2026-12-15.md) selected White Studio because it failed. All other scenes below are disjoint from that 18-clip study. These are synthetic camera moves across HDR panoramas and cannot certify real static stability.

## White Studio

The [picture screen](../configs/experiments/g02_fir_picture_1_5.json) verified the 203-nit reference scale, 0.005-nit floor, frame identity, peak and historical scores. The largest relative peak discrepancy across the pilot and eight other clips was 0.0143%, inside the 0.1% tolerance. This checks storage conversion. The scene-linear target and the display master have different rendering intents.

Across 1,064,585 original shadow samples the shipped median signed difference was −3.944 stops. Mean absolute error was 4.000 stops, falling to 3.295 after a diagnostic midtone exposure fit. Below 2.03 reference nits the error averaged 5.254 stops. Above or at 2.03 it still averaged 3.341. Only 0.10% of output samples reached the measurement floor and no reference sample did. Neither a simple scale mistake nor floor clamping adequately explains this discrepancy.

The filter improved the selected flicker score but barely affected picture accuracy. Moving trail p95 went from 2.175305 to 2.175247 stops and fitted +3 EV PU21 changed by +0.000008 dB. A relative non-regression pass says little about the absolute size of those errors.

## Alignment and interpretation

The [clean alignment check](../configs/experiments/g02_shadow_scale_1_5.json) **failed**. Mean absolute code error was 1.077016 at zero displacement and 1.073048 when sampling the stored frame one row up. The planned transfer attribution stopped there. No image was shifted for scoring.

The [separate codec replay](../configs/experiments/g02_shadow_alignment_1_5.json) passed all nine frames. Across frames the [replay comparison](../reports/h0/g02_shadow_alignment.json) gave 0.226918 codes at zero displacement against 0.230993 at the closest alternative. Comparing clean input to the local replay reproduced the same one-row preference as clean versus stored. This is consistent with a codec effect. It does not prove the codec caused the brightness error. The transfer hypothesis remains untested. Synthetic controls detected planted shifts in all four directions.

## Coverage

**The [supported follow-up](../reports/h0/g02_fir_supported.jsonl) failed qualification.** Ten clips across nine scenes passed. Modern Buildings Night failed reference integrity on all nine frames before candidate scoring. Its first source peak was 420,814,991 nits on the corpus scale against a 1,000,000-nit storage ceiling. No conclusion about filter performance on that clip is possible. An interrupted Windows run produced no rows. The completed run used two workers and recorded the invalid reference separately.

All ten scored clips already passed the 0.10-stop shadow limit. Every clip improved, with median clip p95 falling from 0.0155 to 0.0120 stop. Across 3,079,125 changed pixel-frame locations there were zero detected delayed releases. Worst fitted PU21 losses were 0.000340 dB at −3 EV and 0.001785 dB at +3 EV. Worst trail p95 increase was 0.000014 stop. These are development non-regression results. White Studio remains the only measured failing shadow pilot to cross the threshold.

The [eight-look screen](../reports/h0/g02_fir_picture.jsonl) was incomplete on all eight new scenes. Seven had zero eligible still shadow pairs and one had 102 against 1,000 required. Six had no changed pixels. ACES 1 also lacked a midtone fit. The [separate follow-up](../configs/experiments/g02_fir_supported_1_5.json) selected all remaining scenes with historical measurable shadows and a +3 EV score. This selection biases coverage and cannot estimate a population pass rate.

## Separate full-precision check

The [registered replay](../configs/experiments/g02_reference_replay_1_5.json) found the original EXR. Reprojecting all nine poses in float32 and re-encoding reproduced [every stored code](../reports/h0/g02_reference_replay.json) exactly. This verifies numerical reproduction, without establishing physical calibration.

The [separate comparison](../configs/experiments/g02_fir_float_1_5.json) passed its relative checks on [full-precision truth](../reports/h0/g02_fir_float.json). Shadow p95 fell from 0.019 to 0.014 stop. The clipped-band failure stayed at 0.312 stop. The shipped −3 EV fitted PU21 was 37.4584 dB, **0.3458 dB lower** than with the stored reference. The +3 EV score differed by less than 0.000004 dB. This reference effect exceeds the 0.10 dB candidate allowance at −3 EV on this clip. It cannot be extrapolated to other clips. Keep the two reference versions separate and preserve the original failed screen.

To reproduce locally, run tools.t3.reference_replay with a fresh output directory and use that directory as the --replay argument to tools.t3.fir_picture with a new output file. The runner verifies arrays against the saved hashes and compares re-encoded pixels with the corpus. Raw reports are local under reports/h0, which Git ignores.

## Next decision

Estimate 2–4 engineering days. Audit source clipping in development metadata before another picture comparison. Register paired clean and compressed controls using the same curve and matched transfer settings, independently verify alignment, and isolate shadow bias before proposing any renderer change. Keep the existing picture, trail and stillness limits. Additional independently static shadow failures and locked-off real footage remain necessary.
