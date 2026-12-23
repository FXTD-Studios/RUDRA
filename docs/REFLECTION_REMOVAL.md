# Full reflection removal (experimental)

Use the analytic route. Enable Reflection window, draw a tight feathered outline around the reflection and track it when the glass moves. Select Full reflection removal and Show Picture. The Reflection slider sets how much stays. At 0% suppression is strongest. At 100% the picture is unchanged. An untouched 100% track moves to 0% when enabling the feature. Existing amount animation is preserved. Undo restores the previous state.

The option defaults off. Pause to see the single-frame result. Ordinary playback bypasses this effect. Sequential masters and graded movies can use the preceding aligned frame to recover obscured pixels. Cuts, skipped frames and inconsistent surroundings prevent borrowing. Check a rendered range before delivery.

On analytic EXR output with AI Fill enabled, keep each .reflection.png alongside its EXR. The mask marks unresolved areas and includes the slider weight. The AI pass uses the whole frame for context and adds synthetic luminance texture within that mask, limited to half a stop. Any enabled reconstruction region further restricts the mask. A missing or invalid mask on a marked master stops the fill. Direct movies do not run this AI step.

Bright subject details can be mistaken for glare. A persistent reflected object may remain visible. Spatial continuation can blur hidden features. Generated texture cannot establish what was behind the glass. For critical detail, use a clean plate or another unobstructed view.
