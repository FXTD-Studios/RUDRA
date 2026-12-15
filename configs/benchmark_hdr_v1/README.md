# RUDRA HDR benchmark v1 (BM1): scene registry and coverage

12 Dec 2026. Spec: `docs/roadmap/RUDRA_HDR_BENCHMARK_SPEC.md`. Built by `tools/bm1/registry.py`.

## What this folder holds

**`registry.jsonl`:** one line per scene that RUDRA holds with HDR truth (2,113 scenes). It is built from every
manifest in `rudra_1_5_mix2`. Each line records:
- the scene's source family, licence, and how much footage it has (frames, and clips of consecutive frames);
- every split it is in, per manifest;
- how it has been used (below);
- its median SDR clipping;
- category tags from names, titles and measurements only.

FXTD camera scenes appear only as `fxtd:<hash>`, and one corpus named after the tool that made it as `corpus:d1123eef33c3`. A check against the FXTD manifest's project, scene and camera strings
found none of them in the file.

**`provisional_test.jsonl`:** a stand-in `test` set until the category shoot (below). Built by
`tools/bm1/provisional.py`. It is **not frozen-grade**: no gate result on it counts as a pass.

**Uses recorded**, from the manifests, `configs/experiments` and the T-series reports:

| Use | Meaning |
|---|---|
| `trained` | In a `train` split of any manifest |
| `gated_test` | A gate was scored on it: *Meridian* (Step 9); the moves `test` scenes (the Step 24 test pool behind 26b and 26c) |
| `reported_heldout` | Reported as held-out: moves `test` (Steps 10, 13, 14, 16), Poly Haven stills `test` (Step 16) |
| `val_seen` | In a `val` split: looked at in aggregate to choose between candidates |
| `t_series_dev`, `t_series_score` | Used by T1 or T2 on 12 Dec, for development or for a scored run |
| `test_label_unknown_use` | A manifest calls it `test`, but no record says whether it was scored |

## Findings

**1. No scene is fresh.** Every one of the 2,113 scenes has been trained on, gated on, or looked at.

| Tier | Scenes | Usable for a frozen `test`? |
|---|---|---|
| A: never used | **0** | Yes |
| B: seen only in aggregate (val or held-out), never trained or gated | 44: 20 FXTD, 16 Poly Haven, 5 Netflix clips, 3 HdM | No, under spec section 4: they have informed choices |
| C: trained, gated or used by T1 and T2 | 2,069 | No |

**2. Coverage by category, from names and titles only** (a hint until the pictures are looked at):

| Category | A | B | C |
|---|---|---|---|
| daylight exterior | 0 | 15 | 891 |
| sunset / sun | 0 | 1 | 76 |
| night exterior | 0 | 1 | 405 |
| neon | 0 | 0 | 1 |
| practical lights | 0 | 5 | 676 |
| faces and skin | 0 | 5 | 691 |
| fire | 0 | 4 | 59 |
| water | 0 | 2 | 50 |
| glass and reflections | 0 | 0 | 3 |
| metal | 0 | 4 | 77 |
| fast camera | 0 | 0 | 0 (not measured yet) |
| moving subjects | 0 | 5 | 319 |
| AI-generated | 0 | 0 | 0 |
| archival | 0 | 0 | 0 |
| heavy clipping (median SDR clipping ≥ 5 %) | 0 | 0 | 195 |
| dark scene | 0 | 0 | 0 (not measured yet) |

**3. Manifests disagree about splits.** 158 scenes are in different splits in different manifests.
- For example, `polyhaven:abandoned_parking` and `polyhaven:bank_vault` are `test` in the Poly Haven stills manifest
  but `train` in `corpus_v4c_capped` and `corpus_v4c_commercial`.
- Thirty scenes Step 16 reported as held-out are `train` in corpus_v4c.
- If corpus_v4c trained the shipped learned route, any score on those stills-`test` scenes measured it partly on its
  own training data.

**4. Licences.**
- CC0 (Poly Haven, 978 scenes).
- CC BY 4.0 (Netflix Open Content, 985), whose confirmation from Netflix is still open (docs/LEGAL_QUESTIONS.md Q1).
- The owner's own footage (139).
- HdM Stuttgart's academic licence (11). These can't be used in a commercial benchmark without checking the terms.

## Across all corpora (`source_usage.json`, `tools/bm1/usage.py`)

The registry above reads `rudra_1_5_mix2` only. `source_usage.json` reads all 87 manifests in `G:/datasets/corpora`
(about 70 corpora). It records, per source unit, every split it appears in and in which corpora:
- a unit is a Poly Haven HDRI, an ambientCG asset, a Netflix Open Content title, an FXTD project or an HdM clip;
- FXTD projects, HdM clips and unrecognised sources are hashes;
- for the owner's units, the corpora are counted, not named.

| Family | Units | Never in any `train` split | Those units' other uses |
|---|---|---|---|
| Poly Haven | 1,032 | 7 | all in `val` or `test` somewhere |
| ambientCG | 298 | 6 | all `dev` in the genfill clips |
| Netflix Open Content | 6 titles | 1 (*Meridian*) | Step 9's gated test, spent |
| FXTD projects | 21 | 3 | `val` or `test` in the expansion corpora |
| HdM | 11 | 3 | `val` or `test`; academic licence |
| Other | 30 | 2 | `dev` |

- ***Sol Levante* is not fresh.** Its 5 scenes (1,081 real SDR/HDR frames, `rudra_netflix_realsdr_20261001`) are in the
  `train` split of mix v4c, v10 and v11. A second download would add nothing.
- **Only two units on disk have never appeared in any manifest:** the ambientCG skies DayEnvironmentHDRI113 and
  EveningSkyHDRI048A, from the quarantined holdout candidates of 25 Oct. Of their companions, DaySkyHDRI071A is in a
  `train` split, and the four Poly Haven candidates were rejected then for the same reason. *Correction, 12 Dec:*
  EveningSkyHDRI048A is not fresh as a scene, because its sibling capture EveningSkyHDRI048B is in a `train` split.
  Only DayEnvironmentHDRI113 is fresh.

## What BM1 needs before it can have a frozen `test` split

The registry can supply `train`, `dev` and `val` today. A frozen `test` split, with at least 4 shots per category,
needs fresh material:
1. **Fresh owner footage with truth** (the FXTD camera pipeline), shot per category: faces, fire, water, neon,
   practical lights, glass, metal, night, dark scenes, fast camera moves, moving subjects. Glass is already planned
   for reflection. The shot list is the document "RUDRA HDR benchmark v1: category shoot list" (16 categories,
   about 40 scenes).
2. ~~Netflix Open Content titles not yet ingested~~. None is left. *Chimera*, *Cosmos*, *Nocturne*, *Sol Levante*
   and *Sparks* are all in `train` splits (`source_usage.json`), *Meridian* is spent, and *El Fuente* lists no HDR
   master.
3. **Real SDR with no truth** for the archival and AI-generated categories. These are scored with no-reference
   measures only, and need a licence per clip.
4. **HDRIs not yet used** (CC0), rendered as camera moves. Poly Haven looks fully used. ambientCG lists 440 HDRIs
   (12 Dec), and 109 scenes in them are not in any manifest once sibling captures (A/B) of used ones are dropped:
   77 day environments, 13 night skies, 6 interiors, 4 night environments, 5 evening skies, 2 evening environments,
   2 day skies. The list is `ambientcg_fresh_candidates.json`. The 2K files come to about 1.2 GB. Same-place
   captures under other numbers still need a near-duplicate check after download. Camera moves are synthetic
   motion, so they are never the only evidence (spec rule 9).

Downloading, ingesting and rendering these is the owner's decision (CPU hours, storage, licences).

## Provisional test, until the shoot (`provisional_test.jsonl`)

Built on 12 Dec 2026 from every Poly Haven, ambientCG and FXTD unit that no manifest puts in a `train` split, with
these left out:
- the two ambientCG skies that no manifest has ever named (only one is fresh as a scene, above);
- HdM (academic licence) and Netflix (every title used);
- anything T1 or T2 used.

| Shot | Frames | Uses so far | Tags | SDR clipped (median) |
|---|---|---|---|---|
| `fxtd:1eb54843794d` | 24 of 200 | `test` in 4 manifests | none | 0 % |
| `fxtd:99d74138a478` | 24 of 150 | `val` in 4 manifests | none | 2.3 % |
| `fxtd:e0e3c9181964` | 24 of 50 | `val` in 4 manifests | heavy clipping | 12.4 % |
| `polyhaven:balcony` | 24 of 27 | `test` 10, `val` 6 | daylight exterior | 0 % |
| `polyhaven:epping_forest_01` | 6 | `test` 1, `val` 11 | daylight exterior | 0 % |
| `polyhaven:table_mountain_2_puresky` | 6 | `test` 10, `val` 1 | daylight exterior | 0 % |
| `polyhaven:wasteland_clouds` | 6 | `val` 11 | daylight exterior | 0 % |

Every input file has a SHA-256. Poly Haven paths are relative to `G:/datasets/corpora`. FXTD files are listed only
by hash and a hashed corpus, and their paths are kept in `tmp/bm1_provisional_paths.local.json` (ignored by git), so
a run can find them. A check found no path token from those files in the committed file.

**What it can and cannot show:**
- All 7 shots are stills: no consecutive frames, so flicker and other temporal measures are not covered.
- 4 of the 7 are daylight skies or landscapes. Faces, fire, water, neon, night, glass and moving subjects are absent.
- Every shot has been seen in aggregate in `val` or a reported `test`. A result on it is a direction, not evidence.

**Could be added by rendering (not done, needs the owner's go-ahead for the CPU time):** 9 more units. They are
Poly Haven `nowhere_road`, `penguin_museum` and `sundowner_overlook`, whose rendered camera-move pairs
(`G:/rudra_v02/pairs_moves`) are no longer on disk, and the 6 ambientCG `dev` units, which exist only as
generative-fill research shards. Each would be rendered from its HDRI as camera moves, so it would be synthetic motion
(spec rule 9).
