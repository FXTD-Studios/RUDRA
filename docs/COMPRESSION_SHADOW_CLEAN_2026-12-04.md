# Shadow clean: compression in the shadows when the exposure is raised (4 Dec 2026)

## The problem
H.264 and HEVC spend the fewest bits in the dark parts of a picture. At normal exposure the shadows look clean.
Raise the exposure 2–3 stops (the Exposure slider, or the HDR expansion lifting the low end) and three things show:

- 8×8 blocks (x264);
- flat 16–32 px plateaus that look mottled (x265);
- staircase banding in dark gradients.

Clean compression (1.3) missed this for two reasons:

- It measured the block grid over the whole frame at normal exposure. On x265 the grid stays around 1.00 even when
  the lifted shadows are mottled.
- It wrote the cleaned copy back at 8 bits, so lifting the copy brought the banding steps back.

## What it does now (`app/clean_compression.{hpp,cpp}`)
- **The measure.** `shadow_block_grid` takes the pixels under 25 % (above black), lifts them +3 stops through a 2.4
  gamma, and compares the steps across 8-pixel edges with the steps elsewhere. It is logged and stored in the
  sidecar alongside the whole-frame grid.
- **The clean.** The shadows get their own pass, built in `clean_graph`:
  - spp, qp 4, in the shadow branch (standard and strong only);
  - `atadenoise`: a temporal pass with thresholds of 2–3 codes, against the crawl (standard and strong only);
  - `bilateral` smoothing, which is edge-aware. A plain Gaussian left a dark ring around highlights: pixels near an
    edge go over the limit and stay put, while their neighbours get brightened;
  - `limitdiff`: each pixel may move by at most 1–2.5 codes, tapering to no change at twice that. The codec's small
    steps go; edges and texture stay.
- **The mask.** The cleaned shadows are faded in with `maskedmerge`, using the source's luma: full strength at or
  below *a*, a smoothstep down to zero at *b*, blurred with σ = 4. Highlights and mid-tones are never touched.
- **The copy.** A movie is written as FFV1 at 10 bits, in its own subsampling. That is as fine as 16 bits for a lifted
  gradient (identical scores) at half the size: about 17–25 MB/s at 1080p. A still is written as a 16-bit PNG.

| level | bilateral σS / σR | limit (8-bit codes) | mask a → b | spp in the shadows | temporal |
|---|---|---|---|---|---|
| Light | 4 / 0.015 | 1.0 | 0.10 → 0.30 | — | — |
| Standard | 6 / 0.020 | 1.5 | 0.15 → 0.40 | qp 4 | atadenoise, 5 frames |
| Strong | 8 / 0.030 | 2.5 | 0.20 → 0.50 | qp 4 | atadenoise, 7 frames |

## How strong (`choose_shadow_clean`)
**Auto** is the default. The source panel's **Shadows** picker (Auto, Off, Light, Standard, Strong) can override it;
the choice is stored as `clean/shadows`.

- **A movie** is judged by how hard the codec starved it: bits per pixel, which is file bits ÷ (frames × pixels).
  - HEVC, AV1 and VP9 count ×1.5; a 10-bit source counts ×1.25.
  - 0.20 and up: Off. 0.06 and up: Light. 0.011 and up: Standard. Below that: Strong.
  - Measured values: 10-bit HEVC masters 0.38–0.65; web x264 CRF 28 0.016–0.030; x265 CRF 30 0.012–0.026; an
    8-bit 1440p H.264 at 4.5 Mbps 0.050.
  - Dark scenes compress best, so they come out lowest, which is where the clean is wanted most.
- **A mezzanine codec** (ProRes, DNx, FFV1…) is judged only by what its lifted shadows show.
- **A still** is judged by its block grid.
- **Raising the level:** a lifted shadow grid of 1.15 or more raises the level one step, and 1.08 or more turns
  Off into Light.
- **A clean master's grain is kept.** The cleaner would take as much "texture" from a clean 10-bit master as from a
  web encode, so Auto leaves masters alone.

If ffmpeg has no `limitdiff` or `bilateral` (an old ffmpeg on the PATH), the clean falls back to the block grid alone
and says so in the log. RUDRA's own ffmpeg (March 2025) has every filter the clean uses.

## The test (cloud, 4 Dec 2026)
- **Sources.** 3-second web encodes of the darkest masters in `D:\video`: x264 CRF 28 and x265 CRF 30, both 8-bit.
  Plus `water.mp4`, which is a real 8-bit H.264.
- **Measure.** Each was cleaned by the app itself (Check compression, Auto, which picked Standard for all five).
- **Comparison.** Against the 10-bit master.

| clip | shadow grid at +3 | shadow crawl | PSNR at +0 vs master | input vs cleaned at +0 |
|---|---|---|---|---|
| 04V x264 CRF 28 | 1.194 → 0.938 | 9.62 → 8.50 | 42.50 → 42.73 | 51.5 dB |
| 09V x264 CRF 28 | 1.168 → 0.925 | 4.11 → 3.24 | 41.14 → 41.15 | 51.4 dB |
| 02V x265 CRF 30 | 1.003 → 1.000 | 12.17 → 9.66 | 40.82 → 40.34 | 47.9 dB |
| fire x265 CRF 30 | 1.039 → 0.994 | 9.72 → 8.80 | 41.19 → 41.06 | 50.0 dB |
| water (H.264) | 1.072 → 0.901 | 41.08 → 40.43 | n/a | 56.1 dB |

- **At +3 stops.** Seen with the shadows stretched (`shadow_clean_before_after.png`), the blocks, plateaus and banding
  are gone, and edges and highlights stay. "Shadow crawl" is the frame-to-frame change of the lifted, slightly
  blurred shadows.
- **At normal exposure.** The picture is 48–56 dB from the input, so the clean can't be seen there. Against the
  master it is as close or closer on x264, and 0.1–0.5 dB further on the starved x265 encodes: the price of smoothing
  detail the codec had already turned into plateaus.
- **Speed.** About 4 fps at 1080p on a 2-core cloud machine; most of the filters spread across cores, so a desktop is
  several times faster.

## Tests
- `CleanCompression.TheShadowCleansStrengthComesFromHowHardTheCodecStarvedThePicture`
- `CleanCompression.TheShadowGridSeesBlocksTheWholeFrameMisses`
- `CleanCompression.TheShadowCleanWritesTenBitsAndTakesTheLiftedBlocksAway`: a dark ramp under x264 CRF 36 goes
  from a lifted grid of 1.85 to 1.05, as 10-bit FFV1.
- `CleanCompression.AWebMovieIsCleanedInTheShadowsEndToEnd`: runs when `RUDRA_HARD_CLIP` names a real clip.
