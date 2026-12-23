# RUDRA: read me first

RUDRA turns SDR stills and footage into scene-referred HDR masters.

## Start

1. Open RUDRA, then **File › Open…** (or drop files on the window): a still, a
   folder of frames, or a movie.
2. **1 Look**: set Exposure, Strength and your display's peak. Hold **B** for the
   original SDR; **W** shows a wipe (SDR left, RUDRA right).
3. **2 Check**: peak, average light, light above SDR white, out-of-P3 share and
   the scopes. **Invented pixels** shows what RUDRA made up.
4. **3 Deliver**: Grading master (ACES EXR), HDR10 movie, Broadcast HDR (HLG), or
   Custom… for every other format.

## The learned model

Optional and free: **Look › Download the model…** or **File › Model packages…**.
Each file is checked before it is used. AI fill is experimental and off by
default; review every frame it touches.

## Before final delivery

Check a short export at normal playback speed, especially moving highlights,
glass, dark fades and low-contrast cuts. The default grade can flicker in
clipped highlights or near black. For problem highlights, try the optional
adaptive bright hold on a copy and check that real changes in light survive.

Full reflection removal is experimental. It can soften detail or leave a
reflection behind. AI Fill can add synthetic texture in obscured areas.
Verify critical detail against an unobstructed reference.

The public Windows package excludes the experimental 12-bit movie helper.
For critical HDR work, verify brightness and highlight separation on a
calibrated display. The application cannot measure physical panel brightness.

## Help

- User guide: https://www.fxtdstudios.com/rudra-docs/
- Problems: https://github.com/FXTD-Studios/RUDRA/issues
- FXTD Studios: https://www.fxtdstudios.com

The code is AGPL-3.0-only from 16 Dec 2026 and the current RUDRA ACES 2 and AI Fill v5 model downloads are AGPL-3.0-only (see LICENSE and NOTICE).
