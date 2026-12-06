# Dead pixels: how accurate the finder is, and what changed (5 Dec 2026)

Ahmed asked for a review of whether the dead pixel finder (`core/dead_pixels`, 4 Dec) is accurate. It was not accurate
enough: on realistic footage it found about half of the faults a viewer would see. This note gives the test, what was
wrong, what changed and what is still left.

## The test (`tools/dead_pixel_eval/`)

- **Shots.** Four of the 10-bit masters in `D:\video`: 02V (tunnel, dark), 07V (sunset, sky), 01V (fog, lamps) and
  03V. Each has 96 frames.
- **Faults.** 60 faults per shot, at random places, are planted on a simulated sensor in linear light:
  - hot (full, +0.25, +0.06);
  - dead;
  - two broken photosites side by side.
- **Sensor models.** Two:
  - **pixel-sharp**: the fault on one RGB pixel, the case the unit tests used;
  - **Bayer**: an RGGB mosaic with the fault on one photosite, then OpenCV's edge-aware debayer, which spreads it over about 3 × 3 pixels.
- **Delivery formats.** Each shot is delivered five ways:
  - lossless;
  - ProRes 422 HQ;
  - camera H.264 (CRF 16);
  - web H.264 (CRF 23);
  - web HEVC (CRF 26).
- **What the finder reads.** The 12 frames the app picks, spread over the shot, decoded to rgb24 as the app reads them.
- **Visible and obvious.**
  - A fault is *visible* when it moves some pixel of its 5 × 5 neighbourhood by 0.05 code or more in the delivered
    frames (median over the frames read).
  - It is *obvious* at 0.15 code or more.
- **False alarms.** The same shots are run with no faults planted, so anything found there is a false alarm.
- **Locked-off shots.** Two shots (02V, 03V) are also run as locked-off shots: one frame repeated with fresh sensor
  noise.

Results are in `tools/dead_pixel_eval/results/` (`res_orig_*.json` is the 4 Dec finder, `res_new_*.json` is this one).

## Results

| shots | delivered | obvious faults found, 4 Dec → now | visible faults found, 4 Dec → now |
|---|---|---|---|
| moving (02V, 07V, 01V) | lossless | 54 % → 99 % (321) | 50 % → 96 % (349) |
| moving (02V, 07V, 01V) | ProRes 422 HQ | 48 % → 99 % (178) | 39 % → 91 % (223) |
| moving (02V, 07V, 01V) | camera H.264 (CRF 16) | 51 % → 98 % (272) | 41 % → 90 % (336) |
| moving (02V, 07V, 01V) | web H.264 (CRF 23) | 53 % → 94 % (159) | 41 % → 83 % (206) |
| moving (02V, 07V, 01V) | web HEVC (CRF 26) | 33 % → 72 % (132) | 25 % → 57 % (171) |
| moving, all deliveries | pixel-sharp faults | 56 % → 96 % (564) | 47 % → 89 % (673) |
| moving, all deliveries | faults through the debayer | 42 % → 92 % (498) | 34 % → 84 % (612) |
| locked-off (02V, 03V) | lossless, camera H.264, web HEVC | 54 % → 61 % (548) | 48 % → 54 % (627) |

- **False alarms.** With no faults planted, the 4 Dec finder reported 7 spots and the new one reports 6. All six are
  in the locked-off shots and all six are marked *could be the scene*; the moving shots have none.
- **Doubts on true faults.** On the moving shots, 39 of the 1,110 true faults found (about 1 in 30) are marked *could
  be the scene*, because their surroundings barely move. On the locked-off shots every spot is marked so, as it must be.
- **Full table.** Per shot, sensor and delivery, it is in `tools/dead_pixel_eval/results/dp_table.md`.

## What was wrong

1. **A frame with dark surroundings did not count.** A frame was tested only if a neighbour channel reached 0.10. A
   hot pixel shows best on black, so in a dark shot most frames were never asked: dead pixels on 02V were found 3 of
   10, hot pixels of +0.06 1 of 10.
2. **A fault is seldom one pixel in a delivered file.**
   - The debayer spreads a photosite over about 3 × 3 pixels, and 4:2:0 chroma spreads it over 2 × 2.
   - A web codec makes a 5 × 5 smear of it.
   - Two broken photosites side by side are common.

   The finder compared a pixel with its 8 neighbours and asked it to stand 3 times their range. A spread fault raises
   its own neighbours, so it never passed: 0 of 10 pairs on the pixel-sharp model, and 8 of 15 full hot photosites
   through the debayer.
3. **The fix took out only the centre pixel.** It left the debayer's coloured ring round it.
4. **The app read the first twelve keyframes, not twelve spread over the shot.** The finder needs the scene to move
   under a fault, and the first seconds of a shot often barely move.

## What changed (`native/core/src/dead_pixels.cpp`)

- **Whether a frame could show a fault** is decided per channel and per direction:
  - "up" needs room above the surroundings;
  - "down" needs enough light to fall from.
- **Each pixel is measured against a ring.** The ring is the 16 pixels two away (the 5 × 5 border), which a spot up to
  3 × 3 does not reach. When the pixel is more than halfway clear of it, the 24 pixels three away (the 7 × 7 border)
  are used instead, which gets past a codec's 5 × 5 smear.
- **The threshold** is the largest of three:
  - a floor of 0.05 code;
  - 3 times the ring's spread (the middle half of its values), so fine texture is left alone;
  - 4 times the frame's own noise at that level (the 90th percentile of the residual, per channel, in 32 bins of
    level). This floor keeps grain and a dark area's clipped noise from lining up over a few frames.
- **It must stand out in nearly every frame that could show it.**
  - That means 90 % of those frames, which is 11 of 12. It was 80 %: a far lamp in 02V lit for 10 of 12 frames got
    through.
  - At least half the frames read must have been able to show it.
  - It must never go the other way in another frame.
- **A fault is a spot.** The pixels that stood out are one spot, plus the neighbours that lean the same way on average
  over the frames (the halo). The spot is up to 5 × 5 and stored as a 7 × 7 mask (`DeadPixel::mask`). Wider than 5,
  it is the scene's (a line, a letter, an edge). The fix fills every pixel of the spot from the median of the pixels
  around it that are in no spot.
- **A doubt** (`DeadPixel::doubt`) marks a spot the finder cannot tell from a small light in the scene:
  - **StillArea**: its surroundings did not move over the frames read. The test compares how much a 36 × 36 window
    changes with how much it varies; a smooth gradient that slides counts as motion. Examples: a dashboard in a
    moving car, the far end of a tunnel the camera flies down, a locked-off shot.
  - **Group**: two or more others stood out within 32 pixels (a string of lights).

  The app lists doubted spots marked *could be the scene* and leaves them out of the fix until the user ticks **Fix
  this one** under the loupes.
- **A locked-off shot.** So many spots stay put that the finder keeps only the pixel-sharp ones, using the 4 Dec test,
  each doubted. If there are still more than 512, the page says **Cannot tell on this shot** instead of "No dead
  pixels found".
- **The app** reads keyframes at least a twelfth of the shot apart, so the twelve are spread over the whole shot
  (`clean_compression.cpp`, `find_dead_pixels`).

The memory is 31 bytes a pixel, up from 22 (about 260 MB at 4K), plus quarter-size luma of 32 frames.

## Later the same day: the fix in every render, and spots added by hand

- **Every render now applies the fix.** Before, the fix was applied in the viewer and the app's EXR masters only.
  These paths decode the source themselves, so they brought the pixels back:
  - the movie export (HDR10, HLG, ProRes, from Deliver and from Batch);
  - Batch's EXR renders;
  - the command line.

  The fix now travels in the render's settings (`MasterRequest::dead_pixels`, written to the JSON only when there are
  spots). Every path takes the spots out before anything reads the frame (`apply_dead_pixel_fix`). Batch keeps the fix
  the shot had when it was added.
- **Click to add a spot.** A click on any pixel of the Dead pixels page adds it. It snaps to the pixel within about 6
  screen pixels that stands furthest from its ring, and takes that pixel's spread with it (`dead_pixel_at`). The spot
  is ticked and marked *added by hand*. A click on plain picture adds nothing and says so.
- **Tests.**
  - `VideoGraded.AMovieExportTakesTheShotsDeadPixelsOut`: a hot pixel in a lossless movie, exported as ProRes 4444
    with and without the fix.
  - `DeadPixels.TheFixTravelsWithTheRendersRequest`.
  - `DeadPixels.AClickNearAPixelFindsItAndItsSpread`.
  - `DeadPixelsApp.AClickAddsAPixelTheFinderMissed`.

## Still left

- **Web HEVC at low bitrates.** A photosite becomes a soft 5 × 5 to 7 × 7 smear. 72 % of the obvious ones are found
  now (33 % before); the weakest are not.
- **Weak faults in texture.** A +0.06 hot pixel on a textured, bright area is under the texture's own spread.
- **The border.** Faults within 3 pixels of the frame's edge are not looked for.
- **Doubts on moving footage.** About 1 in 30 true faults is marked "could be the scene" because its surroundings
  barely move (a slow pan). That costs a tick, not a missed fault.
- **A locked-off shot** can only be read for pixel-sharp faults, each doubted: 61 % of the obvious faults (54 %
  before). A sensor's spread faults there are found best on another shot from the same camera that moves.

## Tests

- **Core (`native/tests/test_dead_pixels.cpp`).** The 6 tests from 4 Dec still pass. Seven tests are new:
  - `AHotPixelOnBlackIsFound`;
  - `AFaultThroughTheDebayerIsFoundAndFixedWhole`;
  - `TwoBrokenPhotositesSideBySideAreOneSpot`;
  - `GrainInTheShadowsIsNotASensor`;
  - `ALightThatStaysPutInAStillShotIsKeptButDoubted`;
  - `AGroupOfLightsIsDoubted`;
  - `AFixedSpotLeavesThePictureAroundIt`.

  The first three fail with the 4 Dec finder.
- **App.** `DeadPixelsApp.ASpotThatCouldBeTheSceneIsLeftOutUntilTicked`.
- **Run.** Linux container (GCC 13, Qt 6.4, OpenCV 4.6), 5 Dec:
  - core suite: 574 passed, 49 skipped;
  - app suite: 297 passed, 1 failed. The failure is `Splash.PaintsTheMarkTheWordAndTheProgress`, because the container
    had a blank stand-in for `ui/assets/brand/png`.
- **Not yet built on Windows.**
