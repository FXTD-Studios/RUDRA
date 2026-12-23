# RUDRA 1.5

## Windows x64 • 1.5.0

This Windows release carries forward the [application fixes](RC1_APP_AUDIT_2026-12-20.md) and adds opt-in adaptive bright hold and shadow stabilization for movie exports. Existing projects keep their renderer defaults. The [shadow patch](RC1_SHADOW_STABILITY.md) is experimental and available through the native CLI with `--shadow-filter patch` for limited-range Rec.709 8-bit 4:2:0 sources.

## Known picture limitations

In the [extended development checks](RC1_PICTURE_ACCEPTANCE.md), shadow brightness fluctuated on three measured camera moves. Two failures were concentrated very close to black. Fully clipped regions can lose moving detail during stabilization. Review low-contrast shot boundaries and use an edit list when available.

Standard HD and UHD HDR10 and HLG movie exports now use a guarded HEVC encoder on Windows at up to 60 fps. Encoding can take longer and increase file size. Explicit CRF, preset and experimental QP1 requests keep their previous paths. The [Windows verification report](WINDOWS_1_5_0_VERIFICATION.md) records all 12 standard checks. Earlier measurements below describe older builds.

Reflection tracking and the viewer now share a completed frame when both request the same uncached movie frame. [Full reflection removal](REFLECTION_REMOVAL.md) is experimental and off by default. Persistent glare can remain visible. AI Fill adds synthetic texture. The public Windows download excludes model weights and the experimental 12-bit movie helper.

## Engineering checks on 16 December## Engineering checks on 16 December 2026

[H14](G01_H14_FEASIBILITY_2026-12-16.md) failed both truth-assisted
development checks. Direct correction exceeded the motion limit on 3 of 18
measured scenes per look. Feathering failed on 16 of 18 for ACES 1.3 and
18 of 18 for ACES 2.1. Three further scenes per look lacked motion support.
Neither correction ships. [H16](G01_H16_BOUNDARY_2026-12-16.md) cleared the six measured motion failures using original SDR codes and true HDR luminance. Both looks still failed stillness checks. The shipping cutoff remains unchanged.

[H12](G01_H12_MOTION_2026-12-16.md) identified changes in correction strength
as the leading contributor to added H11 motion errors. [H13](G01_H13_BOUNDED_2026-12-16.md)
removed all 90 neutral chart reversals but failed brightness, contrast and
motion requirements. Eight clipped-band failures remain on this development panel.
H13 passed both the originally recorded non-crossing count and the stricter
corrected matched count. No renderer change is enabled.

Both [H11 shot-level corrections](G01_H11_SHOT_2026-12-16.md) failed. With
recorded metadata, highlight error fell 25.6% against shipped, but nine of
14 comparable shots failed motion checks versus seven for H10. Five shots
had insufficient gain support. The SDR-only estimate increased highlight
error 25.0%. Both corrections remain offline.

All three [H10 highlight experiments](G01_H10_ACES_2026-12-16.md) failed qualification.
The continuous transition preserved protected input locations on 180 frames and
reduced highlight error 23.8% with recorded exposure and grade. Contrast and hue
worsened, and ten motion checks failed. The eight measured clipped failures remain.
No change is enabled.

Both [H9 highlight corrections](G01_H9_ACES_2026-12-16.md) failed on development
material. ACES version alone increased highlight error by 18.5%. Recorded exposure
and grade reduced it by 32.9% but worsened local contrast and failed eight motion
checks. Both changed protected input locations. Neither is enabled.

## Engineering checks on 15 December 2026

The [separate shadow tests](G02_LIFT_FILTER_2026-12-15.md) traced White Studio's
flicker reduction to filtering. The lift missed the brightness target on both
additional scenes and introduced two adjacent-bin brightness drops on Basement
Boxing Ring. Filtering alone passed three stability checks. Rostock had only
313 changed samples and remains incomplete. Neither adjustment is enabled.

The [exposure-fit audit](G02_FIT_AND_STATIC_2026-12-15.md) found a residual 0.146 dB
loss at +3 EV on White Studio with the shipped fit held fixed. A separate correction
below decoded code 40 passed White Studio but failed Rostock Arches on shadow
accuracy and original midtone protection. Both outputs passed the synthetic
static checks. The prototype remains offline.

The [development reference audit](G02_REFERENCE_AND_CURVES_2026-12-15.md) found seven
clips above the storage ceiling. Two −3 EV scores changed by more than 0.10 dB
with float references. One clip lacked exposure fits. Compression alone did not
explain White Studio. Transfer conversion, the full AgX switch and the shadow-only
blend failed their registered tests. Shipped settings remain unchanged.

The [G02 accuracy follow-up](G02_SHADOW_ACCURACY_2026-12-15.md) had insufficient shadow
coverage on eight clips. Ten additional clips passed. Modern Buildings Night failed
reference integrity before scoring. Its separate full-precision check passed, with
shipped −3 EV PU21 0.3458 dB below the stored-reference score. The clipped-band
failure remained at 0.312 stop. White Studio failed clean alignment and passed
a separate codec replay. Its large shadow brightness error remains unresolved.

The [picture experiments](G02_H8_PICTURE_2026-12-15.md) rejected the decoded-input
majority explanation on White Studio and failed to qualify AgX on paired FXTD trims.
An offline shadow filter passed the selected pilot and measured lag controls. Eleven
additional clips passed and six lacked coverage. The filter remains experimental.

Release remains on hold. The original lossless gate still has 46 failures and 17 unmeasured clips.
Both longer smoothing settings failed the development lag test on 11 of 18 sequences each.
The shipped 0.25 s setting remains. A paired HDR diagnostic found too few confirmed static
samples to clear any of the 25 clipped-band development failures. Three synthetic pulse tests
lost coverage to automatic cuts. They passed with the known continuous shot supplied explicitly.

The Artist Workshop master passed the shadow diagnostic. Its native HDR10 delivery failed
at 0.223 stop against 0.10. The separate HEVC control failed at 0.236. Modern Buildings Night
had no eligible samples. A pre-encode report cannot certify the encoded result.

The expanded [paired delivery check](G03_PAIRED_DELIVERY_2026-12-15.md) failed on all four
measurable development scenes in both HDR10 and HLG. Two of six scenes were unmeasured.
Hangar Interior still exceeded 0.10 stop with stable neighbouring RGB values in both formats.
The synthetic coloured fade passed all 12 patches in each format.

Native sequence `deliver` now accepts experimental `--hevc-quality qp4` for HDR10 and HLG.
Initial raw replay checks failed until the probe matched the CLI mastering display and
restored input colour properties. CRF 6 failed all four selection checks. QP4 passed
eight measurable development exports, with one HLG result at 0.099886 stop against 0.10.
Combined output size was 3.47 times the shipped size. CRF 12 remains the default.
See [encoder isolation and limitations](G03_ENCODER_ISOLATION_2026-12-15.md).

The separate native `video` route now accepts experimental `--hevc-quality qp1` for HDR10
and HLG. Shipped video settings failed eight development shadow checks. QP4 failed Hangar
Interior HLG at 0.1025 stop. QP1 passed all eight, reaching 0.0915 stop at worst.
Combined output size was 5.40 times the default. The opt-in replaces preset and CRF
selection. It cannot be combined with those flags. See [video verification](G03_VIDEO_2026-12-15.md).

In a later [offline cost study](G03_VIDEO_COST_2026-12-15.md), fast QP2 failed Hangar Interior
HLG at 0.110050 stop. Medium QP3 met the short cost and stability checks, but increased
shadow variation, suppression of real changes and colour code errors versus QP1. Metro
Vijzelgracht lacked sufficient shadow support. No new product setting was introduced.

The first short QA overhead test failed at both resolutions. The revised meter passed the
two-frame controls. Long renders remain unverified. Initial FFV1 cut fixtures lost required
tags on this system. Tagged MP4 fixtures passed. A narrow-image CPU scope test exposed
empty columns and passed after correction. The QA decoder initially failed the layer check
and has moved into media. Nuke licensing prevented host verification. Resolve remains unchecked.

CLI deliver now accepts optional `--strict-colour`. Supply one explicit `--source-space` and
one positive finite `--nits-scale`. Conflicting EXR primaries stop delivery before encoding.
Existing defaults and desktop controls are unchanged.
See [engineering evidence](ENGINEERING_VERIFY_1_5_2026-12-15.md) for limits and remaining checks.

## Product changes

RUDRA 1.5 makes RUDRA quicker to drive and steadier in use. An **Auto** button picks the source curve, the route,
AI fill and a master for the shot and says why. The new **Queue** tab renders a list of shots with presets and
checks the list before it starts. AI fill flickers less on slow, pumping highlights and checks its own fills for
stripes. In Resolve, a second effect takes its mask from the picture. **Deliver › For** sets every choice for an
HDR TV, a phone or YouTube, or a colourist in one click; the viewer can show the SDR **as graded at 100 nits** beside
RUDRA's HDR; and **Keep super-whites** is no longer experimental and reads ordinary 4:2:0 movies.

The window is built for long sessions: a **Log** panel along the bottom, a **Media** panel with a column table, hover
scrubbing and relinking, a **timeline** with in and out points, markers and J K L, and a **playback cache on disk** so
a long shot plays in real time and a shot opened again is not rendered twice. **Picture only** (Tab) gives the picture
the whole window and keeps the controls you need in see-through floating widgets.

The picture is cleaner too. **Clean skies** takes the bands out of skies and soft gradients from 8-bit sources, and
the purple specks that compressed video left near white are gone from the test movie. Inside blown highlights the
master is closer to Netflix's own HDR (*Meridian*). Each change was checked against footage it was not tuned on (see [Source](#source)).

**Reflection** (Experimental) dims a reflection on glass, a shop window or a watch face, inside a window you draw on
the picture; keys move the window and Reflection with glass that moves through the shot.

A learned shoulder was trained and scored for 1.5 and did not beat the fixed one, so it is not in it (see
[What is not in 1.5](#what-is-not-in-15)). A faster AI fill model (v6) was tried and is not in it either.

RUDRA 1.5 is the final free release.

## Opening it the first time

- **Windows**: if Windows asks, choose **More info** › **Run anyway**.
- **macOS**: right-click RUDRA.app › **Open** › **Open** (or System Settings › Privacy & Security › **Open Anyway**).
- **Linux**: unpack `RUDRA-1.5.0-linux-x86_64.tar.gz` and run `RUDRA` inside it.

Download it only from this GitHub page; the checksums are listed with each release.

## Auto

**Deliver › Auto** sets the shot up in one click and writes the reason in one line under the button:

- **Source curve** from the file's tags: **BT.1886 shoulder** for SDR video (an ACES source stays ACES); for video,
  **Reinhard** when the shot's highlights reach near white and roll off softly (see [Source](#source)). Auto then
  leaves AI fill off: AI fill was checked with the shoulder.
- **Route**: the analytic route, or the learned ACES 2.0 route when the source was made through ACES and the model
  is loaded.
- **AI fill**: on when the largest blown-out area (max of R, G, B at code 250 or above) covers at least 0.25 % of
  the frame, AI generation is on and set up, and the route is the analytic one (AI fill is checked there). Otherwise
  Auto says why it left AI fill off.
- **Master**: an ACES 2065-1 EXR sequence for grading.
- An HDR source is left as it is.

Everything Auto sets can be changed afterwards.

## The window

- **Log panel** along the bottom of the window (**View › Log**, Ctrl+L). Folded, it is one line with the last message
  and a count of warnings and errors; open, it filters by level, searches, copies with times and saves to a file.
  The engine's own messages and Qt's warnings go there too.
- **Media panel.**
  - One **+ Import** (Ctrl+I) for videos, images and image sequences, with sequences found on import by default.
  - A list view that is a table: name, type, duration, frames, fps, resolution, codec, bit depth, colour, start
    timecode, reel, clip colour and flag; click a header to sort, right-click it to choose the columns.
  - Move over a clip to scrub through it.
  - A clip whose file has gone shows **OFFLINE**; **Relink…** finds it again, one clip or every offline clip under a
    folder, keeping its bins, colour and settings.
  - Bins inside bins, clip colours, Good and Bad flags, names of your own, and a **Clip info** panel for the
    selected clip.
  - **Open folder of frames** is off the File menu: import the frames instead (the shortcut still works).
- **Timeline.** The bar under the viewer is now a timeline for the shot:
  - a timecode ruler that zooms (Ctrl+wheel, the Zoom slider, **Fit**) and a strip of thumbnails;
  - **In and out** (I, O, or the I and O chips), loop between them, and drag their edges;
  - **markers** with a note and a colour (M; hover a flag for its note, double-click to edit it);
  - **J K L**: back, stop, forward, with 2× and 4× on a second and third press;
  - thin lanes under the pictures for clipped highlights, crushed shadows, AI fill and what is cached.
  - O and M stay **Open** and **Master** across the app; once you click the timeline they mark out and add a
    marker. The keyboard sheet (?) lists them under **Timeline**.
  - In, out and markers are kept with the shot and saved in the project.
- **Playback cache on disk.** Frames the learned model makes for playback are kept on disk as well as in memory, so
  a shot longer than memory still plays in real time and a shot opened again, or a trim set back, plays without
  rendering again. A paused full-size frame seen before with the same settings comes back from disk too.
  - Memory for playback is now a quarter of the computer's RAM (2 to 32 GB) unless you set it.
  - The cache lane on the timeline shows frames in memory (green) and on disk (dim green); **Cache** under the
    timeline opens its settings: memory, the folder, a size limit (64 GB by default; the shots used longest ago go
    first) and **Clear**.
  - The first time it is used RUDRA says where the cache is and offers another folder. A fast SSD plays best.
- **Source card**: the source's facts in rows (a file without colour tags reads **Not tagged**), the Curve menu with
  the suggested curve under it, amber with **Use** or green **in use**, and three links: **Curve details**, **Try
  curves** and **File report**. **Try curves** shows the frame through every curve of the menu side by side, at -2 EV
  or 0 EV: click the one that looks right and it becomes the Source.
- **Picture only** (Tab, or **Panels | Picture only** on the toolbar): the panels step aside and the picture gets the
  whole window. A glass rail of icons on its left edge opens see-through floating widgets that hold the panels' own
  controls: **Look** (the curve and the reconstruction), **Picture health**, **Highlights**, **Waveform in nits** and
  the **AI fill prompt**. Ctrl+1 to Ctrl+5 open them, Esc closes them, each drags by its head and stays where it was
  left. On Simple's Look the waveform floats over the picture.
- **Reconstruct in the order the work goes**: Source, Picture health, Reconstruction, Highlights, Reflection, then two
  folds for what few shots need: **Calibration** (Calibrate and Reference, which used to sit in Source's Details) and
  Region exposure.
- **Batch is now Queue** on screen: the tab (**Queue · N**), **Add to Queue**, and **Deliver › Queue…**. Settings and
  the command line (`rudra-native batch run`) keep their names.
- **Opening without the compression check**: `RUDRA --no-compression-check` opens shots for that session without the
  automatic check and clean (**Check compression** still runs when asked).

## Source

- A new session starts on **BT.1886 shoulder** (since 1.3.3). The Source panel suggests a source curve from the
  file's tags once the frame's colour has been read (**Suggested Source: …**) and says why.
- **The shot's highlights choose between the shoulder and Reinhard.** Where the tags can only say video, RUDRA reads
  up to 12 frames spread over the shot and looks at how its highlights end. When they reach near white and roll off
  softly (few pixels at 255, no flat clipped areas), the Source card suggests **Reinhard** and Auto takes it;
  otherwise the shoulder stays, with the reason. Scored once, on footage it was not developed on: on Netflix's
  *Meridian* SDR encode it sent 8 of 143 shots to Reinhard and came closer to the HDR than the shoulder by 0.37 dB
  PU21-PSNR at -3 EV (95 % interval +0.12 to +0.73) and 0.53 dB at +3 EV (+0.17 to +1.04); on the *Meridian* and
  *Sol Levante* pairs, 3 of 12 shots, +1.11 and +1.13 dB. Every shot it sent to Reinhard gained, by 4.5 to 8.4 dB;
  on renders through other curves it did no harm (+0.04 and +0.10 dB). It stays on the shoulder whenever a shot
  does not reach near white, which is most shots (115 of the 143), so it leaves much of what the right curve is
  worth for Try curves. Of the ten check shots it changes one (testwindow).
  `configs/experiments/row72_auto_source_softroll_1_5.json`.
- **Source › ACES 2 (SDR 100 nits, Experimental)**: for SDR made with the ACES 2.0 SDR view, the inverse of that view's
  neutral axis, taken from OpenColorIO and applied to each channel. It is marked Experimental: saturated highlights
  come out far brighter, and shifted in hue, than OpenColorIO's full inverse of the view gives. On Netflix *Meridian* frames made through ACES 2 it is closer to the HDR than the
  default by 7.3 dB PU21 at -3 EV (95 % interval +2.7 to +11.7) and 6.8 dB at +3 EV. The older **ACES** entry (a
  curve fit) stays as it was. ACES 1 and BT.2390 were tried the same way and did not pass on *Meridian*, so they are
  not in the menu (`configs/experiments/source_menu_curves_1_5.json`). BT.2390 was tried again as the exact inverse on
  the brightest of R, G and B, keeping each pixel's colour ratios: +1.73 dB at -3 EV (95 % interval -0.18 to +3.71)
  and +1.81 dB at +3 EV (+0.26 to +3.47), so it missed its gate at -3 EV and is not in the menu either
  (`configs/experiments/source_menu_bt2390_maxrgb_1_5.json`).
- **How much the right Source is worth.** On 223 held-out frames made from *Meridian*'s HDR through eight common SDR
  curves (143 shots), reading each frame with the exact inverse of the curve that made it came closer to the HDR
  than the default shoulder by 4.75 dB PU21 at -3 EV (95 % interval +3.3 to +6.2) and 2.8 dB at +3 EV; where the
  menu has that curve, its entry gave +3.2 and +3.0 dB. So when you know how the SDR was made (its grade's output
  transform, a camera's look), choose that Source rather than the default. A measurement, not a change
  (`configs/experiments/source_menu_curves_1_5.json`, step20_part1).
- **Resolve and Nuke projects keep their Source.** A project saved with 1.3 whose Source was AgX, Camera log or sRGB
  would have opened in a 1.5 build with the curve one place up the list (AgX as Reinhard); the plug-in's list now only
  grows at the end.
- **Reconstruct › Limit to a luminance region › Pick from the picture**: click a highlight on the viewer and RUDRA
  sets the region from it, for the reconstruction and the fill.
- **Bright colours keep their hue on BT.1886 shoulder.** The shoulder lifts each colour channel above code 165 on
  its own, so the brightest strong colours came out more saturated and their hue turned a little (on the check shots
  up to +75 % saturation and 7.5 degrees). Each pixel above code 165 now shares half of its brightest channel's lift
  and is then set back to the shoulder's own brightness: the highlight range is exactly as before and only the colour
  changes. Skin, shadows and mid-tones are untouched. Measured against the HDR, the highlights' colour error fell by
  3.3 on three titles it was gated on (*Nocturne*, *Sparks*, *Cosmos Laundromat*; 24 shots; 95 % interval 0.8 to 6.2)
  and by 3.2 on Netflix's *Meridian* SDR encode and *Sol Levante* (147 shots; 1.4 to 4.6). Brightness was unchanged
  on every frame and flicker on every check shot (`configs/experiments/row21b_hue_lum_match_1_5.json`).
- **Fewer purple specks near white on compressed video.** **Fill clipped highlights** smooths a compressed
  source's noise near white; it darkened each colour channel on its own, so a near-white with red a little under
  the clip could turn purple. It now keeps the pixel's lowest channel, and the fill's lift reaches the master as
  the fill computed it on every Source: on a test movie the specks fell from 72,511 to 54 with BT.1886 (444 to 119
  on the default Source). Measured against Netflix's HDR (*Meridian*, 97 frames), the highlights inside clipped
  areas are closer to the truth (+0.13 dB PU21 at -3 EV on the default Source, +1.1 dB on BT.1886), and flicker is
  lower on all ten check shots. `configs/experiments/clipfill_composite_gain_1_5.json`. A last rule then lifts a
  partly clipped near-white's three channels by one amount, coming in gradually as the channels part, and takes
  both counts to 0 with the highlights' truth unchanged (-0.002 dB on *Meridian*). One check shot (water) flickers
  0.011 stop more, inside its registered limit (`configs/experiments/row24b_partial_lift_soft_1_5.json`).
- **Clean skies: fewer bands in skies and soft gradients from 8-bit sources.** On the analytic route an 8-bit source
  (JPEG, 8-bit PNG or TIFF, H.264 or HEVC) is smoothed before the Source curve, only where the picture changes by
  less than 1.5 codes, so edges and texture stay. A compressed 8-bit movie also gets a light frame-to-frame denoise
  that starts again at each cut, and a 10-bit movie master (HDR10, HLG, ProRes) is dithered. In the app, a JPEG or
  a compressed movie is also checked for a codec block grid as it opens, and if it has one **Clean compression**
  makes the cleaned copy without being asked (once per shot; **Use the original** goes back and stays there). The
  command line does not run this check. On the ten check shots
  the banding measure (Netflix CAMBI) fell from 0.8-5.1 to about 0.001, most of it from the dither; detail on
  Netflix *Meridian* is unchanged; flicker is lower on all ten shots, though five were still above 0.10 stop
  on that gate's meter (seven were before; on real exports of the shipped build three are: see
  [What is not in 1.5](#what-is-not-in-15)). On by default: **Reconstruct › Clean skies (8-bit sources)**, or `"clean_skies": false` in the command
  line's parameters. The viewer shows the picture before it; the master carries it. It does not run on the AI
  route, under **Keep super-whites**, or in the OFX plug-in, where the host decodes and encodes the picture.
  `configs/experiments/step15_clean_skies_1_5.json`.
- **Clean compression cleans the shadows** for shots whose exposure is raised. It now measures the codec's blocks in
  the shadows, lifted 3 stops, where they show, and cleans only there (highlights and mid-tones are not touched; at
  normal exposure the copy cannot be told from the source). The cleaned copy is 10-bit, so lifting it does not bring
  the bands back. **Source › Shadows**: Auto (by how hard the codec starved the picture), Off, Light, Standard,
  Strong. On five starved test encodes Auto chose Standard and the lifted block grid fell on every one (for example
  1.19 to 0.94). Details: `docs/COMPRESSION_SHADOW_CLEAN_2026-12-04.md`.
- **The pixel check.** Check compression now first shows what it looks for, on the frame on screen: the picture
  lifted 3 stops, read block by block (8 × 8) in a scan across the viewer, each block marked clean, blocky or not
  shadow (Block map, Heat or Lifted only). The **Pixel inspector**, a small panel in a corner of the picture, shows the
  16 × 16 pixels around the cursor with their codes, which rows and columns step at the block's edge, one row's
  profile and the block's verdict; it moves out of the cursor's way, can be pinned to a corner, and hides to a pill
  (I). Click a block to inspect it; ◀ ▶ step, Worst block jumps, Space pauses, Esc closes. When the scan ends a card
  gives the share of blocky shadow blocks and goes on to **Clean the shadows** (or **Check the whole shot**). The check
  itself, and what it cleans, are unchanged.
- **Clean compression protects timing and texture.** Auto uses motion cleaning alone on eligible 8-bit and
  10-bit constant-rate web movies. Each frame can borrow detail from two frames on either side where the
  pictures match. You can still choose a shadow strength manually or turn off **Clean in time too**.
  Variable-rate movies use the spatial path to retain frame timestamps. Unsupported movie formats, including
  12-bit and alpha video, stay on the original. RUDRA checks the completed movie before opening it and
  measures the block grid on the copy. **Stop** cancels the current run. Use **Clean compression** again
  to return to the original. See [the desktop comparison](CLEAN_COMPRESSION_RC2.md) for results and limits.
- **Dead pixels (Experimental).** Picture health starts with up to 12 frames across the shot, including the
  beginning and end. For intermittent spots it can sample up to 48 frames. Camera profiles let you
  compare checked detections across recordings, calibrate with a dark clip and exchange JSON maps.
  Review the profile on each shot before applying a fix. The finder checks the edges of the picture and leaves uncertain spots unchecked. Review the
  magnified samples for stationary lights before applying a correction. Crowded static shots may show only
  the strongest candidates or report that the finder cannot tell. You can still mark a pixel manually.
  Saved fixes now check the source revision. Recheck older shots whose corrections predate this safeguard.
  **Watch for new ones on every import** remains off by default. See the [RC2 verification](DEAD_PIXELS_RC2.md)
  for the measured detection rates and remaining limitations.

## Deliver

- **A MOV for a single still is refused** with a message, on both routes. The learned route used to write an EXR
  still instead without saying so.
- **MOV only means MOV**: see [AI fill](#ai-fill) for the one case that wrote EXRs beside a movie.
- **For: a preset per screen.** One choice sets every Deliver setting for where the file is going: **HDR TV ·
  1,000 nits (HDR10)**, **iPhone and YouTube (HLG)** or **ACES master for the colourist** (an uncompressed ACES
  2065-1 EXR sequence). The menu reads **Custom** once a setting is changed by hand.
- **HLG on the analytic route**: a movie made from a movie can now be HLG there too (HEVC 10-bit, MP4, as the Export
  sheet writes it). Before, the Deliver tab turned HLG into PQ without a model. A still or a folder's movie stays PQ.
- **SDR as graded (100 nits)** in the viewer's side A: the SDR at the level it was graded at, beside RUDRA's HDR.
- **SDR at 203 nits**, the wipe's side A at every start: the plain SDR (nothing lifted) at HDR's diffuse white, so only
  what RUDRA adds above SDR white differs. The side that read the SDR through the Source curve is now named **SDR
  through the curve** (it was *SDR (original)*, and its highlights were already lifted by the curve).
- **Frames: in to out.** With an in or out point on the timeline, a sequence or movie can render only those frames
  (the Render card's **Frames**). Frame numbers and timecode stay the shot's own. The analytic movie export of a
  movie still renders the whole shot.

## Queue

A **Queue** tab renders a list of shots, on either route.

- **Presets**: seven built-in (ACES 2065-1 EXR half, ACEScg EXR float and half, ACES 2065-1 EXR half + AI fill,
  ProRes 4444 XQ PQ 1,000 nits, HDR10 MP4 PQ 1,000 nits, DPX 10-bit LogC4) and your own, saved by name.
- **A check before it starts**: shots, frames, about how long and how much disk. A drive without enough room stops
  the batch. The check also mentions, without stopping the batch: a missing source file, a source curve that its
  tags contradict, files already in the render folder (the new ones are written beside them as _2, _3 …), another
  program keeping the GPU busy, and shots it could not measure.
- **The GPU is shared politely**: a shot waits while another program holds 6 GB or more of GPU memory or keeps the
  GPU at 50 % or more, and a shot that cannot fit fails with the reason. A model export and a batch shot never use
  the GPU at the same time. A batch on the CPU never waits.
- Exports queued in RUDRA 1.3 are read and kept.
- **The Queue folder is kept, and Ctrl+B uses it** (in 1.3.3 Ctrl+B always rendered to the Deliver tab's folder).
  Changing the folder offers to move the shots still waiting; each shot's folder is in its tooltip.
- **A movie of an image sequence on the analytic route, from the Queue** (10 Dec): a row of a frame sequence now
  offers HDR10, HLG and ProRes 4444 beside the EXR. The frames are mastered to `<shot>/<shot>_frames`, then encoded
  to `<shot>/<shot>.mp4` or `.mov`, as the Export sheet's movie of frames; Stop works in both stages, and a stopped or
  failed render keeps its frames. The Queue used to refuse it ("made on the learned route").
- **The check before a batch** also lists single stills in a MOV batch (they render as EXR stills) and counts the
  AI fill's unfilled-picture layer in the disk total.
- **A big queue never freezes the window**: adding a folder of thousands of frames, the check before a run, and the
  GPU check before each shot (nvidia-smi) now run in the background.
- **Queued shots keep the settings they were added with.** When the Deliver tab has changed since, the Queue tab
  says so and **Use the Deliver tab's** updates the waiting shots. A movie asked of a single still says it renders
  an EXR still.
- **A queue that cannot start says why.** When a queue cannot even start (its lock, its file or its saved state),
  the Log now says which queue stopped and why. Before, it ended without a word and still looked as if it were
  waiting.

## Keep super-whites

- **No longer experimental.** Checked on Windows on a real limited-range Rec.709 movie with detail up to code 247
  (`rudra --headroom-check`: open, preview, seeks, a grade and its undo, playback, an HDR10 export, an EXR still, a
  log movie refused). It works from the 1.5 default Source: turning it on sets Source to BT.1886, which it reads, and
  says so; before, a session on another Source was refused.
- **Reads 4:2:0 and 4:2:2 movies.** Before, it refused anything but 4:4:4, which ruled out nearly every delivered
  H.264 and HEVC file. Luma, where the super-whites are, is read exactly as before; only the chroma is upsampled
  (bilinear, at the movie's own chroma siting).

- **Master EXR works with super-whites**: the frame on screen, or every frame, as float32 linear Rec.2020 EXR
  (1.0 = 203 nits, no display shoulder) with a provenance sidecar. Movies (HDR10, HLG, ProRes, FFV1) already did.
  Log movies stay refused with the reason; the EXR takes any log in the grading app.
- **What super-whites turns off stays off, greyed, and says why**: the model, Fill clipped highlights, Hold steady,
  Anchor to source exposure and Carry source chroma. Before, turning one back on broke the preview with an error.

## AI fill

- **One AI fill: v5, the region fill.** AI fill v3, which filled only fully clipped pixels (and could fill
  shadows), is retired: the version switch is gone, and a project, preset or queued shot saved with v3 runs v5.
  v5 redraws the whole bright region (a window, a lamp, a sky just under white) from the source, its colour and
  level led by the source, and keeps everything outside it. It works on highlights only: crushed shadows are rebuilt
  by Reconstruct's **Shadows** mode and cleaned by **Clean compression**, without AI. Its model is **RUDRA AI fill
  v5** in File › Model packages; the v3 model is no longer used. On the learned ACES 2.0 route Auto leaves AI fill
  off (one check shot flickered past the limit there).
- **Only v5 is offered.** File › Model packages and Check this computer list AI fill v5 alone, so ticking the AI
  fill setup no longer downloads v3 (262 MB) beside it. A v3 folder an older RUDRA downloaded is said once in the
  log, and in Check this computer, to be unused: it can be deleted. A downloaded LoRA is used only when it is v5 by
  its SHA-256.

- **A MOV is only a MOV.** With the AI fill, a movie is made from filled EXR frames; without **Keep the EXR masters**
  those working frames (and their masters) are now removed once the movie is made. They stay if it fails or is stopped.
- **Keep the unfilled picture as a layer** (Deliver > AI fill, ACEScg, off by default): each filled EXR also holds the
  picture before the fill as `master.R/G/B`, beside `rudra.reconstructed` and `rudra.generated`: one file to switch
  or undo the fill in Nuke or Resolve. About 1.5 to 2 times the disk.
- **ACES 2065-1 fills stay RGB only** (ST 2065-4). Until 1.5 the fill wrote its mask channels into the ACES 2065-1
  frame; they now go to `mask/<frame>.exr`, where the master's mask already is.
- **Steadier on slow pumping.** A fill whose brightness drifts slowly over a shot is now settled over time. On the
  check shot 04 the flicker fell from 0.226 to 0.098 stop (p95); the other check shots did not change.
- **Stripe check.** The QC report flags horizontal stripes in a fill (limit 0.03 stop).
- **20 steps instead of 30 by default** (Deliver › AI fill › Advanced): about a quarter faster on 09V (22 against
  29 minutes) with the same flicker and stripe checks passing. 15 passed only just and 12 showed stripes. A shot
  whose time goes into writing frames rather than the model (04) gains little. Your own saved setting is kept.
- **Much faster on 16 GB cards.** On a 16 GB GPU the fill now moves its transformer off the GPU while the VAE turns the
  drawing back into frames. The picture is the same, bit for bit; the VAE no longer waits for memory. On 09V on an RTX
  4080 SUPER one 33-frame window took 131 s instead of 488 s (the VAE's part 5 s instead of 87 s), and the peak GPU
  memory fell from 16.2 to 12.7 GB. Cards of 20 GB or more run as before. If a fill still runs out of GPU memory
  (another program took some), it is drawn again once in low-memory mode, and RUDRA says so. The AI fill preview's
  model is freed before a render, so the two no longer share the card.
- **Faster on long shots.** Each window's finishing work now runs while the GPU draws the next one, and frames are
  written in the background. The result is the same, bit for bit.

## Resolve and Nuke (OFX)

- **RUDRA SDR to HDR (Mask)**: a second effect for hosts that give an effect only one input, such as Resolve. It
  takes its mask from the input picture's luminance.
- **Colour management (OpenFX 1.5)**: the plug-in now also accepts sRGB display input and reads it as the same
  light in BT.1886 codes before anything else sees it. Wide-gamut SDR (P3, Rec.2020) is still flagged, not
  converted. Details: [OFX_PLUGIN.md](OFX_PLUGIN.md).

## After Effects and Premiere Pro (Windows, new)

- **RUDRA SDR to HDR** as an effect for After Effects and Premiere Pro: one plug-in for both, with the same settings and
  the same picture as the OFX plug-in. In After Effects it works in 8-, 16- and 32-bit projects (HDR output needs
  32-bit); in Premiere Pro it takes 8-bit or 32-bit float frames. Install it from **Help › Install the After Effects and
  Premiere Pro plug-in**, which asks for an administrator to copy it into Adobe's shared plug-in folder. Then find it
  under Effect › FXTD Studios in After Effects, or search RUDRA in Premiere Pro's Effects panel.
- **AI fill (experimental)** in both, as in the OFX plug-in: write or suggest a prompt, press Generate, let the
  program render the clip once at full size, and follow or cancel it in a progress window. A finished fill is stored and
  shown again when the project is opened. Details: [ADOBE_PLUGIN.md](ADOBE_PLUGIN.md).
- Windows packages built with Adobe's After Effects SDK carry it. The SDK cannot be shared in the repository, so
  packages built without it, such as GitHub's, do not; macOS comes later.

## Reflection (Experimental)

Reflection splits a reflection on glass from what is behind it, inside a region you give: the plug-in's Mask, or a
window you draw in the app (Reconstruct › Reflection). At 100 %, the default, the result is the master bit for bit;
lower it to take the reflection down. **Draw** marks the window with a drag across the glass, and a dashed outline
shows it on the picture. **Keys** follow glass that moves: Add key keeps the window and Reflection on the frame on
screen, and once a shot has keys a change on any frame is a key there; between keys the window moves in a straight
line, and every master and movie reads the keys at its own frame (diamonds on the timeline show where they are). In
the plug-in, the host's own keyframes and a tracked Mask do the same. Reflection works on the analytic picture: while the learned ACES 2.0 model shows the
picture, the card's **Show the analytic picture** switches the viewer (Deliver is not changed). It is marked **Experimental** because it missed its registered test
(`configs/experiments/step24_reflection_detector_1_5.json`, result_2026_12_06_manual_region_gate):

- On 50 test composites whose base is known, the picture with the reflection taken out was further from that base
  than the master was (0.84 against 0.51 stop of error inside the glass; better on 8 of 50): it removes more than the
  reflection.
- At 50 % on the ten check shots, flicker rose past its limit on six (for example 03V 0.04 -> 0.29 stop, water
  0.04 -> 0.17); 01V, 02V, 07V and testwindow were within it.
- It adds about one second a frame at 1080p.

Finding the glass by itself is not in 1.5: a small detector was trained and missed its validation target (recall
0.53, precision 0.64 against 0.6 each), so the region is always yours to give.

## Fixed in the last review (11 and 12 Dec)

- **A movie is read as it is.** A movie rendered again at the same path is read anew, not from the old movie's
  frames. A movie with no colour tags is read through BT.709 from 720 lines up (BT.601 below), the same way paused and
  playing. A movie whose frames are not evenly spaced (a phone that dropped frames) gives every frame once, in order,
  and plays frame by frame. A 10-bit movie's paused frame keeps its 10 bits whatever ffmpeg is first on the PATH.
- **The learned route's playback cache** belongs to the model and the frames that made it: Use on another model
  package or device, or frames rendered again in place, no longer show the old frames.
- **AI fill across a cut:** each shot is filled on its own; the fill's windows, mask and averages no longer run on
  from one shot into the next.
- **Timecode above 30 fps** (50, 59.94, 60): a Master EXR carries the label exactly, as text, instead of a wrong
  SMPTE timecode (01:02:03:45 was written as frame 05).
- **Clean compression:** a stopped clean can no longer delete the next run's copy; each run writes a file of its own
  and names it the copy only when it is whole.
- **Queue:** Stop stops the running queue only, and the others keep their turn. On Windows a queue no longer stops
  ("The queue state could not be replaced") when the Queue window reads its state at the moment it is saved.
- **Resolve and Nuke:** Output is one setting for the whole clip and can no longer be keyed, so the host and the
  frames agree on the colourspace.
- **Reflection** runs its split on every core, with the same result.

## Engineering checks on 15 December

- **Decoded delivery checks.** [Neutral HDR10 and HLG controls](REMAINING_1_5_2026-12-15.md)
  passed on Windows. Natural footage and colour checks remain open. CTest initially failed
  to discover the app and native tests due to missing DLLs. The isolated native golden check
  passed with runtime DLLs beside the test executable. Full app discovery remains unverified.
- **Opt-in CLI render reports.** [Master and deliver](M3_CLI_REPORTS_2026-12-15.md)
  accept `--qa-report on`. QA reads back the saved EXR or measures the linear master before
  movie encoding. The first Windows regression run failed one delivery subprocess launch
  due to missing runtime DLLs. With the DLLs beside the CLI all 32 native checks passed.
- **Native QA command.** [rudra-native qa](M2_5_QA_CLI_2026-12-15.md) checks linear EXR folders.
  The first Windows CLI run failed one of seven comparisons because declared MaxCLL and
  MaxFALL were written as integers. After preserving decimal declarations all eight CLI
  checks passed, including a new fractional case. The original failure remains recorded.
- **Native QA reports.** The [report builder](M2_4_REPORT_2026-12-15.md) matched all seven
  canonical Python JSON reports byte for byte on Windows. App and Queue integration remain open.
- **Native texture and detail checks.** The [structure meter](M2_3_STRUCTURE_2026-12-15.md)
  matched the Python reference fields and all 21 review decisions across seven cases on
  Windows. The checks remain in native core pending application integration.
- **Native QA exposure change.** The [first implementation](M2_2C_EXPOSURE_2026-12-15.md)
  failed seven frame comparisons. The revised summation order matched all seven Python
  reference cases on Windows. This diagnostic is still awaiting app integration.
- **RGB master reports.** The native video exporter now records 16-bit encoder input for FFV1 RGB and
  uncompressed RGB MOV. Older reports always said 10 bits. The encoding and picture are unchanged.
- **Still-pixel flicker remains above the release limit.** On the lossless B0 master, 46 of 192 clips
  failed the 0.10-stop test. Of these, 38 failed in the clipped band and nine in shadows, with one overlap.
  Seventeen clips had no measurable band. See the [failure list and coverage](H0_1_5_2026-12-15.md).
  Delivery flicker is reported separately.
- **Two automatic curve experiments failed on development material.** Switching the whole curve caused
  picture regressions. Restricting the adjustment to highlights preserved the lower codes, but missed the
  colour, per-input loss and highlight improvement requirements. Neither change is enabled.

The follow-up [known-look highlight experiment](H2_G13_1_5_2026-12-15.md) also failed.
It achieved 28.1% of the available five-curve improvement on development frames against a
60% requirement. No switched frame lost more than 1 dB at 0 EV. The candidate remains offline.

[Two further highlight experiments](H3_H4_1_5_2026-12-15.md) reduced highlight luminance
error on development frames. Both increased local contrast error on 14 of 17 eligible
original trims. The spatially smoothed version also failed the hue check. Neither is enabled.

The [luminance-based highlight experiment](H5_EDGE_1_5_2026-12-15.md) failed a neutral
brightness ramp near 1,000 nits. A higher-precision version passed the ramp but increased
local contrast error, missed the saturated-highlight coverage requirement and lost 1.32 dB
on one AgX-like development frame. Both versions remain offline.

The [two-input highlight correction](H6_SURFACE_1_5_2026-12-15.md) improved mean contrast
accuracy across the development set but increased contrast error on original trims. It failed
the edge reversal and hue checks, and two frames lost over 1 dB at 0 EV. It remains offline.

[Two neighbour-order experiments](H7_ORDER_1_5_2026-12-15.md) preserved the default brightness
ordering of adjacent pixels across 96 development frames. Both increased local contrast and
colour errors and lost 1.46 dB on one original frame. Neither is enabled.

## Known limits in 1.5

These are measured, and they are why the release checks list them. Nothing here was hidden by changing a check.

- **Fully clipped highlights can change from frame to frame on a moving camera.** Where the SDR is clipped flat (code
  255) and the camera moves, the SDR shows no change, but the real scene behind the clip does change, and RUDRA follows
  it. The flicker check treats an unchanged SDR pixel as a still one, so it counts these as flicker: 38 of the 192
  frozen test clips fail it in the clipped band (p95 0.10 to 0.37 stop). On 185 development scenes the true HDR itself
  fails the same check on 109 of 118 measured views, so most of this is real scene change, not added flicker. A
  stabilizer that passes the check (H53) was not adopted, because it also flattens real motion inside the clip.
  Owner decision, 19 December 2026 ([G02 status](G02_STATUS_2026-12-19.md)).
- **Highlight reconstruction is unchanged from the shipped curve.** More than 50 development candidates (H9 to H54)
  for bringing back moving detail inside clipped highlights each lost accuracy somewhere else, so none ships. Learning
  it in the model is planned after 1.5.
- **Stability on real camera footage is not yet verified.** The stability checks run on camera moves rendered from
  HDR panoramas, where the true HDR is known. Locked-off real footage of lamps, windows and shiny surfaces, which would
  confirm the result on real cameras, has not been shot. Measure your own shots with **Check** before delivery.
- **12-bit movie export remains experimental.** The public Windows package excludes the experimental ProRes
  4444 XQ and DNxHR HQX/444 helper. The standard ProRes and DNxHR encoders accept up to 10-bit input.
  For 12-bit RGB frames, use [DPX](RC1_EXPORT_PRECISION.md).
- **Physical HDR calibration remains unverified.** The [ASUS and LG checks](RC2_PHASE1_VERIFICATION.md)
  verify the values sent to the Windows swapchain. They cannot measure panel brightness, highlight
  separation or the display's own tone mapping.
- **HDR scopes on a measured display and the comparison with other tools come after 1.5.** The scopes are checked
  against RUDRA's own numbers, not yet against a calibrated HDR display, and no comparison with other tools is
  published.

## What is not in 1.5

- **A retrained highlight model.** A highlight model that reads the source curve as an input was not trained for 1.5:
  1.5 ships on the fixed BT.1886 shoulder, with the exact inverses in the Source menu.
- **A learned shoulder.** A small network that sets the BT.1886 shoulder per shot was trained and scored on held-out
  footage, including 143 shots of Netflix's *Meridian*. On real camera footage it was level with the fixed shoulder
  RUDRA already uses (33.97 against 33.80 dB PU21-PSNR at -3 EV, inside the noise), so the fixed shoulder stays.
  The experiment is in `configs/experiments/step9_learned_shoulder_1_5.json`.
- **A time-aware highlight model.** A small network that reads five frames and lifts highlights above the shoulder
  was trained (60,000 steps, on Poly Haven camera moves, FXTD Studios datasets and Netflix's *Chimera*, *Sparks* and
  *Nocturne*) and scored against tests frozen before training. On *Meridian* it improved PU21-PSNR (+0.85 dB at
  -3 EV, +0.38 dB at +3 EV) but not ColorVideoVDP, and on the camera moves it did not improve at all, so it failed
  its gate and the fixed shoulder stays. The experiment and its result are in
  `configs/experiments/step10_time_aware_residual_1_5.json`.
- **AI fill v6.** The v5 model was distilled to draw in 8 steps instead of 20. After training it was no closer to
  v5's own 20-step result than v5 run at 8 steps, so it was not shipped: AI fill stays v5 at 20 steps. The
  experiment and its result are in `configs/experiments/step11_ai_fill_v6_1_5.json`.
- **The source curve found from the picture.** A detector meant to tell from the SDR alone which curve made it (ACES
  1 or 2, BT.2390, Hable, Reinhard, AgX-like, clip, camera log) and undo it exactly was built and scored. Overall
  features could not tell the curves apart (macro score 0.29 on held-out renders), so it is not in 1.5; the exact
  inverses stay manual in the Source menu, which gains **Reinhard**. Experiment:
  `configs/experiments/step16_source_curve_1_5.json`. What 1.5 does read from the picture is narrower: whether a
  shot's highlights roll off softly enough for Reinhard (see [Source](#source)).
- **A different default Source.** On Netflix's own SDR (*Meridian*'s SDR encode, 143 shots), reading it with
  **Reinhard** came closer to the HDR than the default BT.1886 shoulder. Tested on three titles it had not been
  chosen on (*Nocturne*, *Sparks*, *Cosmos Laundromat*; 24 shots), Reinhard was better in the darker exposures
  (+1.60 dB at -3 EV) but not in the highlights (-0.31 dB at +3 EV, 95 % interval -2.58 to +1.72), so the default
  stays the BT.1886 shoulder; Reinhard stays in the menu (`configs/experiments/row24a_default_source_1_5.json`).
- **A shoulder with a Reinhard top.** The BT.1886 shoulder below its knee and Reinhard above it came closer to
  Netflix's HDR on *Meridian* (+1.33 dB PU21 at -3 EV, +0.45 at +3 EV), but it raised flicker on every check shot (by
  0.003 to 0.013 stop) and its gain on the 12 aom test shots was not certain (95 % intervals reaching -0.31 and -0.40
  dB), so it failed its registered gate
  (`configs/experiments/row24c_hybrid_source_1_5.json`). It is neither the default nor in the menu; **Try curves**
  shows Reinhard beside the shoulder on any shot.
- **Lamps lifted apart from white surfaces.** The idea was to sort the SDR's near-white areas into light (lamps, the
  sun, reflections) and surface (paper, walls, shirts) and lift only the light above the shoulder. Rules on each area's
  size, contrast, falloff and saturation could not tell the two apart on the development footage: how far an area
  sits above the shoulder in the HDR depends mostly on the curve that made the SDR, which the picture does not reveal.
  A small network (about 30,000 weights) that looks at a small picture around each area was then trained. On the
  validation footage it gained 0.16 dB PU21-PSNR at -3 EV (95 % interval -0.33 to +0.66), short of the +0.3 dB it
  needed before the held-out test, so it was not scored on *Meridian* and the shoulder stays as it is
  (`configs/experiments/step13_light_surface_1_5.json`, result_2026_12_05).
- **Flicker under 0.10 stop on every shot.** Clean skies and the specks fix lowered the master's own flicker on all
  ten check shots. Measured on real exports of the shipped build, three are still above 0.10 stop (p95): 03V 0.25,
  water 0.15 and Porch 0.14. Holding bright still pixels steady too lowered all three (03V 0.22, water 0.13, Porch
  0.10) and raised none, but did not bring 03V and water under 0.10, so it failed its registered gate and is not on
  (`configs/experiments/row20_bright_still_hold_1_5.json`). This is a known limit of 1.5.
- **AI fill only where nothing is left.** A version of AI fill that keeps the master's own level and adds detail only
  in the fully clipped core (codes 250 to 255) was scored on 97 Meridian frames (64 shots) against the HDR truth. At
  -3 EV it was 0.10 dB below no fill at all (95 % interval -0.33 to +0.10 dB) and level with v5 (+0.06 dB, interval
  -0.51 to +0.65), so it passed neither registered gate and is not in 1.5: AI fill stays v5 at 20 steps
  (`configs/experiments/step17_fill_detail_on_master_1_5.json`, result_2026_12_04).
- **A learned compression clean.** A network that reads five frames was trained twice to put back what web
  encoders throw away (x264 and x265 at CRF 20 to 30), against the 10-bit masters. On held-out footage it brought
  59 of 60 encodes closer to their masters, but only by +0.46 dB on average (+0.39 dB at +3 EV), short of the
  +1 dB its gate asked for; it still smoothed fine texture a little and cut frame-to-frame crawl by 8 %, not 25 %.
  A bigger model on four times the data fitted its training footage better without doing better on new footage.
  **Clean compression** stays the motion clean (`configs/experiments/step25_v3_compression_model_1_5.json`).
- **A stronger sky clean, and Clean skies on 10-bit sources.** **Clean skies** acts on 8-bit sources only. A deeper
  source, such as a 10-bit HEVC movie, has no 8-bit steps, and the row says "nothing to do" there. A stronger clean of
  flat gradients, also run on 10-bit sources and the learned ACES 2.0 route, was tested on real 10-bit shots: it took
  away the source's own fine grain, which dithers its gradients, and left them flatter, so it is not in 1.5
  (`configs/experiments/step27_flat_skies_1_5.json`). The viewer now dithers its 8-bit and scRGB output, so a
  pushed exposure no longer shows steps that the master does not have.
- **More precision from neighbouring frames.** Averaging each frame with its aligned neighbours, kept within half a
  code of the source so nothing it adds contradicts the file, was tested on 88 camera-move clips. On compressed
  sources it helped very slightly; on clean 8-bit and 10-bit sources aligning the frames cost more detail than the
  averaging recovered, so it is not in 1.5 (`configs/experiments/step28_frame_stacking_1_5.json`).

## Privacy and licences

- **ONNX Runtime's telemetry is off.** ONNX Runtime's official builds can write telemetry events (on Windows through
  Windows' event tracing, on by default). RUDRA now turns them off when it starts, on every system.
- **DirectML in the privacy policy.** On Windows, Microsoft's DirectML (which runs RUDRA's models on the GPU) writes
  diagnostic events through Windows' event tracing too, and RUDRA cannot turn those off: Windows decides whether
  they are sent to Microsoft, under your diagnostic data setting (Settings > Privacy & security > Diagnostics &
  feedback). Nothing goes to FXTD Studios, and RUDRA still has no account and no telemetry of its own. Details:
  [PRIVACY.md](PRIVACY.md), section 3. The macOS and Linux builds do not use DirectML.
- **The Linux package names its system libraries.** The libraries in `lib/` that come from the build system are
  listed with their package, version and licence in `licenses/system-libraries.txt`, and each package's licence
  files are in `licenses/system/`. ICU 73.2, which comes with Qt, is now in [NOTICE](../NOTICE) with its licence.

## For developers

- Training-data tools for later releases: SDR paths through OCIO, a damage stage, camera moves through HDRIs, a pair
  generator and a data report.
- The 1.5 training set: 1.09 hours of video in 2,598 shots in its training split (1.33 hours, 3,135 shots in all
  splits) from Netflix Open Content (now with *Chimera* at 59.94p and *Cosmos Laundromat*), *Tears of Steel*, Poly
  Haven and FXTD Studios datasets, three named cinema cameras (RED EPIC-X Dragon, Sony F65, ARRI ALEXA). The plan's
  target of 2 hours and five cameras was not reached; the data gate (`configs/data_gate_1_5.json`) is set just under
  what is held, so the set can only grow.
- CI runs the release workflow on every pull request into main labelled `release`. Publishing still happens only
  from a tag.
- **The GPU parity probe finishes on Direct3D 12.** `rudra-gpu-parity` stopped inside the NVIDIA driver once it had
  made every check; the static hold and the timings now run on a device of their own. `--one-device` keeps the old
  way, and `--debug-layer` turns on Direct3D's debug layer (D3D12, D3D11).

## Credits

[Netflix Open Content](https://opencontent.netflix.com/) (*Meridian*, *Nocturne*, *Chimera*, *Sparks*, *Sol Levante*, © Netflix, Inc.; the HDR grade of *Cosmos Laundromat*, a Blender Foundation film, CC BY), licensed under
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/legalcode), was used to train and score the 1.5 experiments
above: frames were sampled and converted (colour space, resolution, crops); the footage is not redistributed. Netflix
provides it as is, without warranties, and does not endorse RUDRA. No model in this release was trained on it.

[*Tears of Steel*](https://mango.blender.org/), (CC) Blender Foundation | mango.blender.org, licensed under
[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/), is in the 1.5 training set (frames sampled and converted;
not redistributed, and no frame of it is published: its actors keep their personality rights). No model in this
release was trained on it either. Full
notices: [NOTICE](../NOTICE).
