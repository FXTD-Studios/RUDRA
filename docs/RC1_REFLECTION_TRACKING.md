# Reflection window tracking in RC1

Open a movie or numbered image sequence in the analytic viewer. Pause on a frame with clear detail on the surface you want to follow. Enable **Reflection window** and draw an ellipse, rectangle or free shape. Finish drawing and leave Edit points before tracking.

1. Set the in and out points if you only want part of the shot.
2. Choose **‹ Track** or **Track ›** beside Autokey. Both start at the displayed frame. Run both directions to cover a shot from a middle frame.
3. Scrub through the result. Each successful frame has an ordinary editable key. A pass stops before an existing key, at the range boundary, or when the match becomes unreliable.
4. For a bad pass use **Undo**, adjust the window and run again. Cancel discards the current pass. If tracking loses the surface, the status message identifies the failed frame. Successful earlier matches are kept. Beyond the last key, the usual hold or interpolation still applies.

Tracking adds a starting key when needed and preserves the existing Reflection amount curve. It works independently of Autokey. The project, viewer and master request use the same keys. The default amount remains 100%.

## What follows the motion

The tracker uses matching detail inside the hard window boundary. Feathering still controls the rendered edge. The app reads source frames at up to 960 pixels on the long side, independently of the real-time playback proxy. Backward movie tracking uses individual frame reads and can be slower.

The tracker follows the dominant visible texture. A bright featureless patch, a moving object behind the glass, a cut or a change in reflection can lose the match or follow the wrong layer. Include stable detail on the surface and review the result. Free points follow a perspective transform. Rectangles and ellipses retain their shape with translation, rotation and uniform scale.

This feature uses the single RC1 Reflection window. The broader Masks v2 layer stack, boolean operations and automatic reflection detection are separate work.

## Verification

The synthetic 352 × 160 test moves a textured pane one pixel per frame against a stationary background. Maximum centre error over 100 advances was 0.013574 pixels. The test also checks that a blank frame cannot overwrite the last valid window. This measures synthetic translation only. No frozen real-glass score or general production accuracy is claimed.

The application tests exercise a compressed H.264 pan and a freeform PNG sequence, cancellation, manual keys, amount interpolation, project serialization, the master request at different frames and Undo. These checks cover the mask passed to export. They do not assess the quality of reflection separation.
