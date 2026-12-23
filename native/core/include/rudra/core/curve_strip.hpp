#pragma once
// 1.5 checklist row 45 (8 Dec 2026): the Source card's "Try curves" strip. The frame on screen read through each
// Source curve of the menu, side by side, so the right curve can be picked by eye. The menu's right curve is worth
// +3.18 dB PU21 at -3 EV on Meridian against the shoulder (reports/step20/curve_aware.md), and tags cannot say
// which curve made an SDR (source_curve.hpp suggest_source_curve), so the strip shows them instead of guessing.
// No detector: what the strip shows is each curve's own analytic baseline, nothing is chosen for the user.

#include <span>
#include <vector>

#include "rudra/core/composite.hpp"
#include "rudra/core/fields.hpp"
#include "rudra/core/image.hpp"
#include "rudra/core/source_curve.hpp"
#include "rudra/core/view.hpp"

namespace rudra {

// The size a tile is drawn at: the frame scaled down (an average over each block, never up) to fit this side.
inline constexpr int kCurveStripSide = 192;

struct CurveStripTile {
    SourceCurve curve = SourceCurve::Unknown;
    Rgb8Image picture;   // the baseline through the SDR view at the strip's exposure (exposure_bracket)
};

// `sdr` scaled down to fit `max_side` (the average of each block of source pixels; an SDR already small enough is
// copied as it is).
SdrImage curve_strip_thumbnail(const SdrImage& sdr, int max_side = kCurveStripSide);

// One tile per curve in `curves`, in that order, from `small` (curve_strip_thumbnail): the analytic baseline the app
// builds for that Source (baseline_curve_params with the frame's `scalars` and `corpus_ev`, and `params` with its
// Source set to the curve and its calibration and reference left out, since they were fitted for one curve; the
// hue rule and own_codes as `params` has them), shown as exposure_bracket at `ev` stops (-2: the light up to
// about 800 nits on an SDR screen). Unknown is skipped (the menu does not offer it).
std::vector<CurveStripTile> curve_strip(const SdrImage& small, const FrameScalars& scalars, float corpus_ev,
                                        const CompositeParams& params, std::span<const SourceCurve> curves, double ev);

}  // namespace rudra
