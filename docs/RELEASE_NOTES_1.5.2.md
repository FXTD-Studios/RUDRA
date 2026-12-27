# RUDRA 1.5.2

A colour repair. Bright colours now keep the hue they have in your SDR video.

**Your pictures change.** With **Source: BT.1886 shoulder** (the default), bright coloured areas look different from 1.5.0
and 1.5.1. To match a shot you already delivered, finish it in the version you started it with.

After installing, choose **Help › Install the OFX plug-in for Resolve and Nuke** again (and the After Effects and Premiere
Pro one), with those programs closed: the plug-ins are not replaced until you do.

## Fixed

- **Warm light turned pink, and pale blue sky turned purple.** Sunset skies, sand in the sun, fire and white clothes in
  warm light were the worst. Bright colours now keep the hue of the SDR.
- **Exported files did not have the colour the viewer showed.** The 1.5.0 notes say bright colours keep their hue. That
  correction reached the viewer, but a later step, **Carry source chroma**, took it out of every exported file. The viewer
  and the file now follow one rule.
- **Brightness stays as it was.** Shadows, mid-tones and greys do not change. Small clipped cores (a bulb, a flame) can
  come out up to about 0.2 stop lower.
- **A clip with a space in its name failed in the Queue** on the analytic route when it was exported to EXR ("Render name
  must contain only letters..."). The folder and files now get an underscore for each space.
- **Queue:** the panel on the right no longer runs off the window when a shot is selected.
- **The export matches the viewer on Rec.709 and sRGB shots.** Deliver kept **Learned ACES 2.0** from the last job, and shots
  added to the Queue without being opened always used it. A shot whose **Source** is not **ACES** now starts on the analytic
  route, on screen, in Deliver and in the Queue. Learned runs on it only when you choose it in **Deliver › Source** for that
  shot. ACES shots start on your last choice. (A movie export of part of a shot, from an EDL, still needs the learned model.)
- **Movies without colour information** (most AI clips) can be exported as movies from the Queue without opening them first.
  They are read as Rec.709, and the log says so.
- **Closing RUDRA just after opening a clip could crash it.**
- **White lights stay white.** **Fill clipped highlights** could turn a sun or a lamp that is white in the SDR pink or red.
  It now makes them brighter without changing their colour. It is less strong on small, nearly white lamps, which also
  flicker much less (`configs/experiments/row73_fill_near_white_1_5_2.json`).
- **AI fill:** the switch under **Light › Highlights** now follows the viewer's **AI fill** button.

Measured on Netflix's own SDR beside its HDR master (*Nocturne*, *Sparks*, *Cosmos Laundromat*; 24 shots), the colour error
in bright areas fell by 5.3 on average against what 1.5.1 exported (95 % interval 1.5 to 9.8), and by 4.7 in the skin range
(1.8 to 8.5). Eighteen of the 24 shots came closer to the master and six moved away
(`configs/experiments/row21c_hue_full_1_5_2.json`).

## Which route for your video

- **Rec.709 and sRGB need no model.** Both use the analytic route. Rec.709 works on the default Source. For sRGB, choose
  **Source: sRGB, plain clip**; when a file is tagged sRGB, RUDRA suggests it (**Use**) and **Auto** sets it.
- **RUDRA ACES 2, the optional learned model, is only for SDR made through ACES 2.0.** On any other video it can make
  windows and skies far too bright.

## Changed

- **Camera pixel profiles is hidden.** Recording a profile did not work well enough: calibrating with a lens-cap clip was
  blocked, and two ordinary clips confirmed too few spots. The dead pixel finder and marking a pixel by hand stay
  (Experimental), and shots keep the fixes they already have.

## Known limits

- Strong sunsets look calmer than in 1.5.1. That is the SDR's own colour; add saturation in the grade if you want more.
- RUDRA ACES 2 and the other Source curves are not changed.
- **Small lamps in a dark, strongly coloured room can still flicker a little** (bare bulbs in an orange tunnel), more on 8-bit
  H.264 and HEVC files. If you see it, switch **Fill clipped highlights** off for that shot.
- A faint warm edge can remain around a sun or a lamp when you look far down into the highlights. Switching **Fill clipped
  highlights** off removes it.
- **The plug-ins start on Source: BT.1886**, as before, so older projects do not change. Choose **BT.1886 shoulder** for the
  same picture as the app.

Everything new in 1.5 is in the [1.5.0 release notes](https://github.com/FXTD-Studios/RUDRA/blob/main/docs/RELEASE_NOTES_1.5.0.md).
