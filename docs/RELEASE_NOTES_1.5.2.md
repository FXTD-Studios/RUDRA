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

Measured on Netflix's own SDR beside its HDR master (*Nocturne*, *Sparks*, *Cosmos Laundromat*; 24 shots), the colour error
in bright areas fell by 5.3 on average against what 1.5.1 exported (95 % interval 1.5 to 9.8), and by 4.7 in the skin range
(1.8 to 8.5). Eighteen of the 24 shots came closer to the master and six moved away
(`configs/experiments/row21c_hue_full_1_5_2.json`).

## Known limits

- Strong sunsets look calmer than in 1.5.1. That is the SDR's own colour; add saturation in the grade if you want more.
- RUDRA ACES 2 and the other Source curves are not changed.

Everything new in 1.5 is in the [1.5.0 release notes](https://github.com/FXTD-Studios/RUDRA/blob/main/docs/RELEASE_NOTES_1.5.0.md).
