# RUDRA HDR benchmark specification

12 Dec 2026. Status: **specification**. Nothing in it has been built or scored yet. It reuses RUDRA's existing
practice: registered experiments in `configs/experiments/`, frozen recipes with SHA-256, each test set scored once.

## 1. Purpose

One reproducible benchmark that every 2.0 change, and any competitor comparison, is scored on:
- the same source material for every algorithm;
- scored in linear light against true HDR where it exists;
- split by **scene**, not by frame;
- with a frozen evaluation split that is never used to tune anything.

## 2. Categories

Each shot is tagged with every category it fits. Each test split needs at least 4 shots per category, or the category
is reported as "not covered" rather than averaged away.

| Category | Why it's in | Main risk measured |
|---|---|---|
| Daylight exteriors | Everyday case | Do-no-harm on unclipped detail |
| Sunset / sun in frame | Large smooth clipped areas | Highlight roll-off, banding |
| Night exteriors | Shadows and practicals | Shadow noise, lamp cores |
| Neon | Saturated emitters | Hue keep, gamut excursions |
| Practical lights (lamps, windows) | Small clipped sources | Small-region fill, flicker |
| Faces and skin | Viewers notice | Skin hue and level unchanged |
| Fire | Moving, self-luminous, no rigid motion | Temporal validity must protect it |
| Water | Glints that change every frame | Temporal (known 1.5 limit) |
| Glass and reflections | Two layers | Reflection gates; no-glass negatives |
| Metal | Speculars on moving objects | Moving highlights |
| Fast camera movement | Motion blur, parallax | Motion model, occlusion |
| Moving subjects | Occlusion | Validity classes |
| AI-generated footage | 8-bit, unusual noise | Banding, flicker |
| Archival footage | Grain, damage, untagged colour | Unknown-colour policy, grain kept |
| Clipped highlights (heavy) | The reconstruction's core case | Reconstruction quality |
| Dark scenes | Crushed blacks | Shadows mode, banding |

## 3. Sources

Only material whose licence allows the use, with the licence recorded per shot in the manifest.

| Source | Truth | Licence | Notes |
|---|---|---|---|
| Netflix Open Content (*Meridian*, *Sol Levante*, *Nocturne*, *Sparks*, *Chimera*, *Cosmos Laundromat* HDR grade) | Yes (HDR masters) | CC BY 4.0 (Cosmos: CC BY 3.0 original) | Already used by 1.5; attribution as in `NOTICE` |
| Poly Haven HDRIs with synthetic camera moves | Yes | CC0 | Already used; synthetic motion, so never sole evidence (rule 9) |
| The project's own camera footage with real SDR and HDR paths | Yes | Owner's | Names never go in the repo or reports |
| Real SDR with no HDR truth (archival, AI-generated, web) | No | Per clip | Scored with no-reference measures only (QA meter, banding, flicker) |
| Real glass / no-glass captures | Paired | To be shot | Needed for reflection (Step 26d plan) |

SDR is made from the truth through several real SDR paths: the ACES 2.0 SDR output, the ACES 1 RRT/ODT, BT.2390,
Reinhard, a camera's Rec.709 look, and an AgX-like curve. Then the damage stage: codecs at web bitrates and 8-bit
quantisation. The curves are those of `configs/experiments/source_menu_curves_1_5.json`, so the benchmark measures
reading an SDR whose curve isn't known.

## 4. Splits

| Split | Use | Rule |
|---|---|---|
| `train` | Model training only | — |
| `dev` | Tuning, ablations, threshold exploration | May be looked at freely |
| `val` | Choosing between candidates before registration | Looked at in aggregate; not per-shot tuning |
| `test` (frozen) | One registered score per candidate | Recipe and hashes frozen first; scored once; never tuned on |
| `competitor` | Head-to-head with other tools | Clips whose licence allows uploading to third parties; scored once per tool version |

- **By scene.** A scene (one continuous take or location) is in exactly one split. Titles with few scenes go whole
  into one split.
- **Already spent:** the ten check shots (`D:\video`, scored by Steps 10, 20, 26b, 26c), 26b's and 26c's test
  composites, and *Meridian* as Step 9's test set. They may be reported as informational, never as a gate for a new
  candidate. *Meridian* remains usable as a `val` title for new work only if a new `test` title replaces it.
- **Unspent:** the real-glass set (`configs/compare_set_reflection_1_5.json`), kept for reflection's final test.

## 5. Measures

| Measure | Where truth exists | Without truth | Tool |
|---|---|---|---|
| PU21-PSNR at −3, 0 and +3 EV | yes | — | existing quality benchmark (`training/quality_benchmark.py`) |
| ColorVideoVDP (JOD) | yes | — | `cvvdp` (`metrics` extra) |
| Highlight error inside clipped areas (stops, linear light) | yes | — | as Step 21/24 |
| Hue error of bright saturated colour (ΔE ITP) | yes | — | as row 21b |
| Skin hue and level | yes | yes (against the SDR through its curve) | as row 21b |
| Still-pixel flicker p95 per band | — | yes | **QA meter** (`rudra/qa/hdr_qa.py`) |
| Exposure flicker relative to the source | yes | yes | QA meter M4 |
| Banding (CAMBI) | yes | yes | as Step 15 |
| Detail and structure (edge energy against the truth or the source) | yes | yes | QA meter M4 |
| Gamut excursions, invalid values, MaxCLL/MaxFALL | yes | yes | QA meter |
| **Active coverage**: the share of eligible pixels and frames a stage actually acted on | yes | yes | each stage's own record; QA meter |
| Time per frame and peak memory, per GPU and CPU | — | — | `native/bench/`, Tracy |

All image measures run in linear light on the delivered encoding decoded back (so they test what's delivered), at a
fixed analysis size recorded in each result.

## 6. Coverage rule (no passing by switching off)

Every registration names, before scoring, the share of eligible content its method must act on. For example: the
temporal pass must change at least X % of clipped still pixels on the test split, and the reflection method must
act on at least Y % of visible reflection area. A candidate below its coverage floor **fails**, whatever its other
scores. Each per-shot result reports coverage beside quality, so a method that does well only where it chose to act
is visible.

## 7. Protocol

1. Write the registration in `configs/experiments/<step>_2_0.json`: hypothesis, candidate settings, data recipes and
   their hashes, measures, gates, the coverage floor, and the decision rule. Commit it before any `val` or `test`
   number exists.
2. Develop on `dev`. Compare on `val`.
3. Score `test` once. Record the result in the same file under `result_<date>`.
4. A fix after a failure is a **new** registration, written before it's scored (1.5 practice).
5. Paired bootstrap 95 % intervals by shot. A gain counts only if the interval's lower end is above the registered
   margin.

## 8. Competitor comparison

- Tools: Runway Ruby (API), Topaz Hyperion 2.5 (API or desktop), tool D (a hosted API or ComfyUI), tool C
  (its app). Resolve's inverse DRT is a deterministic baseline. Colorfront isn't licensed and is noted as
  not tested.
- Same SDR clips (the `competitor` split), the same decode back to linear Rec.2020, and the same measures. Each tool
  runs at its defaults and at its best documented setting.
- Uploading clips to a third party needs the owner's approval and a clip licence that allows it. API costs are
  estimated before running.
- Results are published with tool versions and dates, including where RUDRA loses.

## 9. Reproducibility

- A manifest per split: shot ID, scene ID, category tags, source licence, truth path, SDR recipe, SHA-256 of every
  input.
- Results JSON per run: code commit, model SHA-256, settings, machine, every measure per shot.
- A run that can't find an input fails. It never substitutes a different one.
