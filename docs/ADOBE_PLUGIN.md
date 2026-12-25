# RUDRA SDR to HDR in After Effects and Premiere Pro

**RUDRA SDR to HDR** is one effect for both programs (`RUDRA.aex` on Windows, `RUDRA.plugin` on a Mac). It gives the picture of the
[OFX plug-in](OFX_PLUGIN.md), with the same controls. This page is about **AI fill (experimental)**, which works as it
does in Resolve and Nuke: the same settings, the same background job, the same stored fills.

## On a Mac

`RUDRA.plugin` runs on Apple silicon and Intel, macOS 13.3 and later: the analytic route, and learned ACES 2.0 through
RUDRA on the same Mac. AI fill uses RUDRA's own setup there (Apple silicon with 16 GB); from the plug-in it is untried.

Adobe's SDK may not be passed on, so the DMG that GitHub builds has no Adobe plug-in. Build it on the Mac with the
After Effects SDK for macOS from Adobe's developer site, Xcode (or `xcode-select --install`) and CMake:

```
git clone --branch v1.5.1 https://github.com/FXTD-Studios/RUDRA.git
cd RUDRA
scripts/build_adobe_mac.sh --sdk ~/Downloads/AfterEffectsSDK_27.0.0_mac.zip --install
```

It builds, tests and installs into `/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/FXTD`, and leaves
a zip of the plug-in in `dist/adobe`. On Apple silicon, `scripts/package_mac.sh` puts the plug-in in the DMG, and then
**Help › Install the After Effects and Premiere Pro plug-in** installs it. The log is `rudra_adobe.log` in `$TMPDIR`.

Tried on a Mac (25 Dec 2026): the effect loads in After Effects and Premiere Pro and Exposure changes the picture. The rest of
the list at the end of this page has not been gone through there.

## What AI fill needs

RUDRA on the same computer with AI fill set up (Reconstruct › AI generation › Setup…, with AI fill v5 from File › Model
packages), and an NVIDIA GPU with 16 GB. Then **Help › Install the After Effects and Premiere Pro plug-in**: besides
copying the plug-in it writes where RUDRA's AI fill is (`%LOCALAPPDATA%\FXTD Studios\RUDRA\ofx_engine.json`, the file the
OFX plug-in reads too). Choose it again after you set up AI fill or move RUDRA.

Give RUDRA the clip's own Rec.709 codes: put it **first** on the layer or clip. In After Effects set Working Space to None
or Rec.709 Gamma 2.4 (Project Settings › Color). Linear outputs need 32 bits per channel; PQ works in any.

## Draw a fill

1. Open **AI fill (experimental)** and press **Edit prompt…** to say what the clipped areas show ("overcast sky over the
   sea"), or **Suggest prompt** to have one written from the frame on screen and edit it. Empty draws from the picture
   alone.
2. **From frame** and **To frame** count from the clip's own first frame, 1. Leave both at 0 for the whole clip; try a few
   frames first.
3. Press **Generate**. It turns AI fill on and opens the progress window.
4. Let the program render each of those frames once at full size:
   - **After Effects:** set the Composition panel's Resolution to **Full** and preview the layer.
   - **Premiere Pro:** choose **Sequence › Render In to Out**. Playback skips frames to keep up, so it can leave some out.
5. When the last frame is in, the fill is drawn beside the program: about 20 minutes for 100 frames of 1080p at 30 steps.
   You can go on working; keep the program open, as the fill ends with it.
6. When the window says it is ready, press **Refresh status**. The program draws the frames again, with the fill.

## The controls

| | |
|---|---|
| **Progress window** | Frames collected, then how much is drawn. **Cancel** stops either; the frames stored are kept. Closing the window stops nothing: **Refresh status** opens it again. |
| **Cancel** | The same, from the effect. |
| **Refresh status** | Draws the picture again and shows the progress. |
| **Prompt strength, Steps, Seed** | As in the OFX plug-in: 1, 30 and 0 are what AI fill v5 was tested with. |
| **Alpha: What AI drew** | Puts the drawn areas in the alpha, to check or key them. |
| **Clear stored fill** | Deletes this effect's stored frames and fills from the disk, after asking. Copies of the effect use the same ones. |

Until the fill is shown, a line and a bar along the bottom of the picture say what to do: green while frames come in, blue
while it is drawn, red when something needs you. A ready fill is shown clean.

## Stored fills

A finished fill is kept on the disk (`%LOCALAPPDATA%\FXTD Studios\RUDRA\ofx_fill`, about 30 MB a frame at 1080p) and shown
again whenever the project is opened; nothing is drawn twice. It belongs to the settings it was made with: another prompt,
strength, step count, seed, Source, Recovery or luminance limit shows the picture without it, "out of date", until you
Generate again or set it back. Exposure, Output and Alpha can change freely. Undo works: undoing a Generate brings the
fill before it back.

If the picture coming into RUDRA has changed since (a grade put above it, or the effect copied to another clip), the
picture without the fill is shown and says so. Put it back, or press Generate to draw this one; the first is kept.

## When something goes wrong

- `%TEMP%\rudra_adobe.log` says what each button did, which frames came in and why one was not taken. The job's own log is
  `job.log` in the fill's folder.
- **"This frame came at a reduced size":** Resolution is not Full (After Effects), or the monitor's is not (Premiere).
- **Premiere took the wrong frames:** press Generate with the playhead on the clip's first frame. A Premiere that does not
  tell the effect where its clip starts counts from the playhead.
- Start a fill in After Effects or Premiere itself, not in a Media Encoder or `aerender` job: the fill ends when that
  program does. Exports of a **ready** fill work anywhere on this computer.

## Not checked yet

The plug-in is tested in a stand-in for both programs (`tests/conform/test_adobe_host.cpp`), not certified in them. Before
a release, in current After Effects and Premiere Pro:

0. On a Mac: the effect is listed in both programs; Exposure at -3 darkens the picture; About, and the prompt's window with
   typing, paste (Cmd-V), Return and Escape.
1. An old project opens with its RUDRA settings unchanged.
2. A trimmed clip, playhead in its middle: Generate says the clip's own number of frames.
3. Preview at Full (After Effects), Render In to Out (Premiere): every frame is taken and the fill starts.
4. Cancel in the window and in the effect, while collecting and while drawing.
5. Refresh status shows the finished fill, also on frames rendered before; save, quit and open: still there.
6. Undo of Generate and of a prompt; Reset; a copied effect; a clip cut in two; time stretch and a reversed clip.
7. One press opens one window in Premiere.
