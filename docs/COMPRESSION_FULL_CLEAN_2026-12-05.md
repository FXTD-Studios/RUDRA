# Clean compression across the whole picture: the motion clean (5 Dec 2026)

Ahmed asked: could Clean compression be made better, to remove the compression fully? This note answers that.

- **What the 1.5 clean does now.** It cleans the codec's 8 × 8 grid (spp) and the shadows (the shadow clean,
  `COMPRESSION_SHADOW_CLEAN_2026-12-04.md`). Measured against the masters, that moves most web encodes *away* from the
  master.
- **What is new.** A motion-compensated temporal clean. It is the first step that moves every encode tested *closer*
  to its master, in every tone.
- **What no filter can do.** Remove compression fully. Most of what still separates a web encode from its master is
  detail the codec threw away, and putting it back needs a trained model (see the end).

## The test (`tools/compression_eval/`)

- **Clips.** 48 frames (from 1 s in) of six 10-bit masters in `D:\video`: 01V, 02V, 04V, 07V, 09V and fire.
- **Encodes.** The shadow-clean doc's web encodes, x264 CRF 28 and x265 CRF 30 (8-bit 4:2:0), plus x264 CRF 20 (a good
  encode) on 02V, 07V and 09V. That makes 15 clip/codec pairs.
- **Cleaners.**
  - The 1.5 clean is reproduced as the app runs it (`clean.py`: 5 probe frames, spp qp from the block grid, the shadow
    level from bits per pixel, `clean_graph`).
  - The motion clean runs through `mctf_cli`, which is `native/core/src/motion_clean.cpp` between two ffmpegs.
- **Scores** (`metrics.py`), each against the master:
  - PSNR of luma at +0;
  - PSNR of luma lifted +3 stops, the way a raised exposure or the HDR shadows show it;
  - SSIM;
  - PSNR of chroma;
  - the error near strong edges (mosquito noise);
  - the error in flat areas;
  - the error of the frame-to-frame change in flat areas (crawl);
  - the lifted shadows' block grid (the app's own measure).

## Every spatial filter moved the encode further from the master

These were tried first on 02V x264 CRF 28, on the whole picture. The input is 40.52 dB at +0. Each change below is
against the input.

| filter | at +0 | at +3 | crawl | high-frequency detail kept (input 0.75) |
|---|---|---|---|---|
| spp, quality 6, qp 6 / 10 / 14 | -0.01 / -0.47 / -1.01 | -0.06 / -0.58 / -1.17 | -0.07 to -0.05 | 0.62 / 0.54 / 0.47 |
| nlmeans s 1.5 / 3 | -0.11 / -0.76 | -0.13 / -0.91 | -0.01 / 0.00 | 0.66 / 0.51 |
| fftdnoiz with the frames each side, σ 2 / 4 | -0.04 / -0.33 | -0.07 / -0.37 | -0.11 | 0.64 / 0.61 |
| vaguedenoiser | -0.33 | -0.36 | -0.06 | 0.58 |
| the 1.5 clean (spp + shadow clean, Standard) | -0.48 | -0.59 | -0.10 | 0.63 |

A spatial filter cannot tell the codec's damage from fine detail, so it takes both.

Across all 15 pairs, the 1.5 clean is -0.17 dB at +0 and -0.23 dB at +3 on average, and worse than the input on 9 of
15. The exceptions are the darkest clip (04V, +0.21) and the good encodes. This confirms what the 4 Dec doc saw on two
of its clips. The shadow clean was chosen for how the lifted shadows look, and that look is kept below.

## The motion clean (`native/core/include/rudra/core/motion_clean.hpp`)

A codec's damage is different in every frame. The picture under it is the same picture, moved.

- **Averaging in time.** Each frame is averaged with two frames before and two after, after moving them onto it:
  - block matching on a luma pyramid (16 × 16 blocks every 8 pixels, a search of ±24 pixels);
  - neighbours' vectors tried again, so a block lost in a repeating texture takes the motion around it;
  - half a pixel of refinement;
  - a smooth vector field between block centres.
- **A weight per pixel.** It falls to nothing where the moved neighbour does not match (5 × 5 mean difference,
  tolerance 3 codes): a new object, an occlusion, a wrong vector.
- **Chroma** follows the luma's vectors, with its own check.
- **Cuts.** Frames are never averaged across a cut (the block means' correlation falls under 0.4).
- **No dependencies.** No OpenCV, no Qt: the core stays headless.

| clip | encode | input vs master, dB (+0 / +3) | 1.5 clean, change | motion clean, change | motion clean, chroma | motion clean, crawl |
|---|---|---|---|---|---|---|
| 02V | H.264 CRF 20 | 45.48 / 38.72 | +0.07 / +0.09 | +0.41 / +0.49 | +0.48 | -19 % |
| 07V | H.264 CRF 20 | 46.30 / 39.79 | +0.02 / +0.02 | +0.46 / +0.41 | +0.63 | -15 % |
| 09V | H.264 CRF 20 | 45.06 / 39.83 | +0.16 / +0.27 | +0.16 / +0.29 | +0.51 | -15 % |
| 01V | H.264 CRF 28 | 41.93 / 36.86 | -0.24 / -0.52 | +0.21 / +0.24 | +0.33 | -4 % |
| 02V | H.264 CRF 28 | 40.52 / 33.87 | -0.48 / -0.59 | +0.22 / +0.24 | +0.13 | -13 % |
| 04V | H.264 CRF 28 | 43.02 / 36.95 | +0.21 / +0.25 | +0.10 / +0.09 | +0.09 | -5 % |
| 07V | H.264 CRF 28 | 41.48 / 34.95 | -0.54 / -0.70 | +0.21 / +0.20 | +0.12 | -7 % |
| 09V | H.264 CRF 28 | 40.27 / 35.29 | -0.04 / -0.08 | +0.08 / +0.10 | +0.12 | -4 % |
| fire | H.264 CRF 28 | 42.23 / 35.93 | -0.38 / -0.56 | +0.06 / +0.04 | +0.04 | -0 % |
| 01V | HEVC CRF 30 | 41.39 / 36.25 | +0.13 / +0.23 | +0.17 / +0.21 | +0.30 | -5 % |
| 02V | HEVC CRF 30 | 40.42 / 33.78 | -0.41 / -0.50 | +0.10 / +0.12 | +0.14 | -9 % |
| 04V | HEVC CRF 30 | 43.11 / 37.02 | +0.15 / +0.20 | +0.07 / +0.08 | +0.15 | -6 % |
| 07V | HEVC CRF 30 | 41.89 / 35.20 | -0.96 / -1.15 | +0.10 / +0.08 | +0.15 | -4 % |
| 09V | HEVC CRF 30 | 40.76 / 35.77 | -0.03 / -0.06 | +0.02 / +0.06 | +0.16 | -4 % |
| fire | HEVC CRF 30 | 42.26 / 35.96 | -0.21 / -0.28 | +0.08 / +0.07 | +0.05 | -3 % |

- **Closer to the master on all 15.** On average +0.16 dB at +0, +0.18 dB at +3, SSIM +0.001, chroma +0.23 dB, the
  edge error -0.05 code and crawl -0.04 code.
- **Most gain on the good encodes** (CRF 20, up to +0.46 dB) and on the ones with fine moving texture.
- **Least on the starved HEVC.** Its plateaus are the same in every frame, so there is little to average.
- **Variants tried.**
  - Three frames each side instead of two: about the same (+0.15 dB on 6 pairs) for half again the time.
  - A tolerance of 4 codes instead of 3: the same.

### And the shadow clean after it

The lifted shadows' block grid, and the fidelity, on four pairs. A clean picture is 1.00, and the masters measure
1.00 to 1.02.

| pair (Auto level) | input | 1.5 clean | motion clean | motion + shadow clean at Auto | motion + shadow clean one level down |
|---|---|---|---|---|---|
| 02V H.264 28 (Standard) | 1.017, 40.52 dB | 0.983, -0.48 | 0.979, +0.22 | 0.986, -0.54 | 0.980, +0.04 |
| 04V H.264 28 (Standard) | 1.044, 43.02 dB | 0.977, +0.21 | 0.987, +0.10 | 0.977, +0.20 | 0.976, +0.28 |
| 07V HEVC 30 (Strong) | 0.999, 41.89 dB | 0.997, -0.96 | 0.993, +0.10 | 0.998, -1.08 | 0.995, -0.42 |
| fire H.264 28 (Standard) | 1.096, 42.23 dB | 0.994, -0.38 | 1.052, +0.06 | 1.003, -0.34 | 1.021, +0.03 |

The motion clean alone takes the lifted grid as low as the shadow clean on 02V and 07V, but not on fire and 04V. The
shadow clean at the Auto level, after it, gives back all the fidelity. One level down keeps the grid at the master's
level and stays closer to the master than the 1.5 clean on every pair. So **with the motion clean on, Auto takes the
shadow clean one level down** (Standard → Light, Strong → Standard, Light → Off). A level picked by hand in
**Source › Shadows** stays as picked.

## In the app (`native/app/clean_compression.cpp`)

- **When it runs.** For a lossy movie (not ProRes, DNx, FFV1…) in YUV 4:2:0 or 4:2:2 at 8 to 10 bits, progressive,
  square pixels, not rotated, when Clean compression finds something to clean. Turn it off with the QSettings key
  `clean/motion` = `off`.
- **How it runs.** On a worker, as one job: ffmpeg decodes (spp first, when the block grid asks for it) to raw 16-bit
  YUV, the core cleans, and a second ffmpeg encodes. The second ffmpeg runs the shadow clean, writes FFV1 at 10 bits
  in the source's subsampling, and keeps the source's sound, metadata, rate and colour tags.
- **Progress and fallback.** Progress shows in the status bar and the Source card. If it fails (an ffmpeg without
  `-vsync`, a broken pipe), the log says why and the clean runs as before.
- **On or off.** The pixel check's card has **Clean in time too (movies)**, on by default. It sets `clean/motion`.
- **Stop.** While a clean runs, the Source card's Compression row says **Stop**, and the check's card says **Stop
  cleaning**. Either ends the ffmpeg (or the motion clean), removes the unfinished copy and leaves the shot the
  original. Tests: `CleanCompression.AStopLeavesTheOriginalAndNoCopy` and
  `CleanCompression.TheChecksCardStopsACleanAndOffersTheMotionClean`.
- **The sidecar and cache.** The sidecar records `motion_clean_radius` and `motion_clean_sigma`. The cache folder's key
  includes the motion clean, so a copy made without it is not taken for one made with it.
- **Speed.** About 1 frame a second at 1080p on the 2-core cloud machine, which was shared with another job. That is
  about four times the 1.5 clean's time there. The block search and the warp spread across cores, so a desktop is
  several times faster. This is not yet timed on the PC.

## Why not "fully"

- **The gap left.** After the motion clean, the encodes are still 40-47 dB from their masters. Most of that gap is
  detail the codec discarded: fine texture, grain, the edges of small things. The CRF 28 encodes keep about 75 % of
  the master's high-frequency energy in textured areas. Removing artifacts cannot bring back what is not there; only
  a model that has learnt what such detail looks like can restore it.
- **The next step.** A learned restoration model, trained on RUDRA's own pairs. The pair generator already has the
  damage stage (`pipeline/damage.py`: JPEG, x264 and x265 at 0.03-0.25 bpp) and the commercial corpus.
- **Its design.** It should be temporal, like Step 10's time-aware residual, and take the motion clean's aligned
  neighbours as input. It would be judged by these tools against the masters. That is GPU training, so it belongs in
  Part B or 1.6.
- **Pretrained models.** Public ones (FBCNN, SCUNet and others) are mostly trained on DIV2K, whose licence is for
  academic research. That is the same reason HdM is out of RUDRA's data.

## Tests

- **Core (`native/tests/test_motion_clean.cpp`).**
  - `BlockMatchingFindsAShift`;
  - `NoiseThatChangesEveryFrameAveragesOutAndDetailStays`;
  - `SomethingNewInANeighbourIsNotSmearedIn`;
  - `StrengthZeroAndAMissingNeighbourChangeNothing`;
  - `AShotComesOutInOrderAndNothingCrossesACut`.
- **App.**
  - `CleanCompression.TheMotionCleanIsForLossyMoviesAndKeepsTheSourcesSoundTagsAndRate`;
  - `CleanCompression.TheMotionCleanMakesATenBitCopyWithEveryFrame`, which runs ffmpeg: 24 frames with sound, 10-bit
    FFV1, and a stop when asked.
- **End to end.** `CleanCompression.AWebMovieIsCleanedInTheShadowsEndToEnd` passes with `RUDRA_HARD_CLIP` set to the
  02V CRF 28 encode. The sidecar says "motion clean (5 frames) + shadow clean (…)".
- **Run.** Linux container (GCC 13, Qt 6.4, OpenCV 4.6):
  - core suite: 574 passed, 49 skipped;
  - app suite: 297 passed, 1 failed. The failure is the splash test, because the container had a blank stand-in for
    `ui/assets/brand/png`.
- **Not yet built on Windows.**
