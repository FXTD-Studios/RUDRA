# RUDRA 1.5.1

A repair release. If you use RUDRA in DaVinci Resolve or Nuke, or on a Mac or Linux, install it. Pictures from the RUDRA
app itself are the same as in 1.5.0.

After installing, choose **Help › Install the OFX plug-in for Resolve and Nuke** again (and the After Effects and Premiere
Pro one), with those programs closed: the plug-ins are not replaced until you do.

## Fixed

- **DaVinci Resolve:** in Resolve 21 the RUDRA effect loaded, but its picture never reached the viewer, so no control seemed
  to do anything. It does now. A matte in the alpha (**Alpha › Luminance limit** and the others) no longer changes the
  colour at its soft edges.
- **Nuke:** dragging a slider could leave the node black with "no picture from the input", whatever was changed afterwards.
  An error on the node now goes when a control or an input changes.
- **Help › Install** replaced a plug-in only when its version number was older. It now compares the files.
- **Mac: movies.** RUDRA started from Finder said ffmpeg was missing. The Mac package now carries ffmpeg.
- **Mac: plug-ins.** The installed plug-in kept the mark macOS puts on downloads, and a host could refuse it.
- **Clean compression** failed with ffmpeg 9 ("Unrecognized option 'vsync'").
- When a movie cannot be read, RUDRA says why, in ffprobe's own words.

## New

- **After Effects and Premiere Pro on a Mac**, on Apple silicon and Intel, macOS 13.3 and later. If your copy's **Help ›
  Install** says it carries no Adobe plug-in, see [the Adobe guide](https://github.com/FXTD-Studios/RUDRA/blob/main/docs/ADOBE_PLUGIN.md#on-a-mac).
- **The Linux package carries ffmpeg**, so nothing else is needed for movies. The download is larger.

## Changed

- **OFX: Alpha is one setting for the clip** and no longer takes keyframes.
- **OFX, analytic route:** Strength and Recovery are greyed when **Fill clipped highlights** is off, since they act only on
  that fill. For brightness use Exposure.
- **Models:** the app now gives RUDRA ACES 2 and AI fill their present licence, AGPL-3.0 (since 16 December 2026). Copies
  you obtained before that under Apache 2.0 keep it.

## Known limits

- Tested by hand in Resolve Studio 21 and Nuke 17.1 on Windows. Other versions and Linux hosts were not tried by hand.
- AI fill from the Mac Adobe plug-in has not been tried.
- The Windows installer is not signed: Windows may ask, then choose **More info › Run anyway**. On a Mac, right-click
  RUDRA.app and choose **Open** the first time.

Everything new in 1.5 is in the [1.5.0 release notes](https://github.com/FXTD-Studios/RUDRA/blob/main/docs/RELEASE_NOTES_1.5.0.md).
