#pragma once
// The composite: picture = composite(sdr, fields, scalars, params). A pure
// function, the one every user control lives in (NATIVE_ARCHITECTURE.md 4 and
// docs/composite.spec.md). It exists once as a spec and twice as code: this
// file (fp32, the CPU path and the reference) and the render layer's shader.
//
// Port of the tail of rudra/sdr2hdr.py SDR2HDRNet.forward (as fed by
// training/infer_sdr2hdr.py predict_fields) plus Region EV from
// rudra/delivery/controls.py, which is also what ui/compositor.js runs.

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "rudra/core/fields.hpp"
#include "rudra/core/image.hpp"
#include "rudra/core/calibration.hpp"
#include "rudra/core/masks.hpp"
#include "rudra/core/reference_fit.hpp"
#include "rudra/core/source_curve.hpp"

namespace rudra {

enum class RecoveryMode : std::uint8_t { All, Highlights, Shadows, Off };

// The three constants a model package carries (manifest.json).
struct ModelConstants {
    float log_scale = 16.0f;
    float max_hdr = 4.0f;       // network units: 4.0 = 40 000 nits
    float corpus_ev = -1.0f;
};

// The analytic reconstruction's constants, whatever package is installed: the
// inverse at the plate's own exposure (corpus EV 0, as sdr2hdr_image_v8's) and
// the network convention's 40 000-nit ceiling.
inline constexpr ModelConstants kAnalyticConstants{16.0f, 4.0f, 0.0f};

// One luminance-qualified EV band, in absolute nits (Rec.2020 luma).
struct RegionBand {
    double low_nits = 0.0;
    double high_nits = 0.0;
    double ev = 0.0;
};

// The bands the Region EV panel opens with. Neutral: ev 0 everywhere.
std::vector<RegionBand> default_region_bands();

bool any_graded(std::span<const RegionBand> bands) noexcept;

// The reconstruction region (spec revision 2, RUDRA 1.1, 5 Nov 2026): where
// the reconstruction may act, by the SDR's Rec.709 luma (0..1), set by the
// artist. Off (the default) is revision 1's fixed priors, bit for bit. On, the
// priors are weighted by compact smoothstep ramps:
//
//   highlights  1 at y >= highlight_from + softness/2, 0 at y <= highlight_from - softness/2
//   shadows     1 at y <= shadow_below - softness/2,   0 at y >= shadow_below + softness/2
//   band        both ramps over [band_low, band_high] (replaces the two above)
//
// each scaled by its own strength, and wherever the gate is exactly 0 the
// composite returns the baseline itself (the pixel is preserved bit for bit).
// A region only narrows the reconstruction: its weights multiply the priors,
// so it never reconstructs where revision 1's priors would not, and the clip
// fill (which is divided by the default priors) stays correct.
struct ReconstructionRegion {
    bool enabled = false;
    bool band = false;                 // one luma band instead of highlights + shadows
    float highlight_from = 0.75f;      // ramp centre
    float highlight_softness = 0.10f;  // ramp width (0 = a hard edge)
    float highlight_strength = 1.0f;   // 0..2
    float shadow_below = 0.15f;
    float shadow_softness = 0.10f;
    float shadow_strength = 1.0f;
    float band_low = 0.50f, band_high = 0.90f;
    float band_softness = 0.05f;
    bool operator==(const ReconstructionRegion&) const = default;
};

// The region's checks: every value finite, luma in [0, 1], softness in
// [0, 0.5], strength in [0, 2], band_low < band_high. Empty when valid.
std::string reconstruction_region_error(const ReconstructionRegion& r);

// 1.5 (29 Nov 2026): the region from a point picked on the picture, its SDR level `level` (0..1; the app's 5 x 5
// mean of the three channels). Highlights + shadows: the highlights start kRegionPickBelow under it, so the picked
// area and everything brighter is in (shadows unchanged). Band: a band kRegionPickBand either side of it. The region
// is turned on; the other settings are kept. AI fill follows the region too, so this also says where it may draw.
inline constexpr float kRegionPickBelow = 0.03f, kRegionPickBand = 0.06f;
ReconstructionRegion region_from_pick(ReconstructionRegion r, float level) noexcept;

// The compact ramps (fp32, as composite.frag).
float region_ramp_up(float y, float at, float softness) noexcept;
float region_ramp_down(float y, float at, float softness) noexcept;
// The region's highlight and shadow weights at luma y (both 1 when off).
void region_weights(float y, const ReconstructionRegion& r, float& highlight, float& shadow) noexcept;

struct CompositeParams {
    RecoveryMode mode = RecoveryMode::All;
    float strength = 1.0f;
    bool preserve_outside = true;
    std::vector<RegionBand> regions;       // empty or all ev 0: no grade
    double region_softness_stops = 1.0;
    // Roadmap 3.1: the curve the artist says made the SDR. The baseline is
    // its inverse; Unknown is the ACES inverse every master so far used.
    SourceCurve source = SourceCurve::Unknown;
    // Roadmap 3.2: the artist's anchors over that curve (calibration.hpp);
    // empty for none. Applied only when the result is monotone.
    std::vector<CalibrationPoint> calibration;
    // Roadmap 3.4: the reference match (reference_fit.hpp); empty for none.
    // A reference is an anchor at every code, so when set it replaces the
    // calibration.
    ReferenceFit reference;
    // Roadmap 3.3: painted masks gating the bands' qualifiers (masks.hpp);
    // null or empty for none.
    std::shared_ptr<const MaskSet> masks;
    // 13 Oct 2026: the master exposure, in stops. Part of the grade: the whole
    // picture times 2^exposure_ev before the Region EV bands read it (they see
    // the exposed nits), clipped at the model's ceiling. 0: no change, bit for bit.
    double exposure_ev = 0.0;
    // Spec revision 2 (5 Nov 2026): where the reconstruction may act. Off: revision 1.
    ReconstructionRegion region;
    // 24 Nov 2026: the SDR holds the source's own codes (a still, or a movie as the app reads it), not BT.709 light
    // re-encoded as sRGB (the command-line video path): BT.1886 and BT.1886 shadows then read each code as the
    // BT.709 video code it is (source_curve.hpp source_curve_params). Other curves: no change.
    bool own_codes = false;
    // 1.5 rows 21b and 21c (baseline.hpp ShoulderHueKeep, configs/experiments/row21c_hue_full_1_5_2.json): on the BT.1886
    // shoulder, bright colours keep the SDR's hue at the shoulder's own brightness. On by default from 7 Dec 2026; the
    // full rule from 1.5.2. False gives the shoulder alone. Other Source curves: no effect.
    bool shoulder_hue_keep = true;
};

// The gate of spec section 2 steps 3 and 4 for one pixel: the priors at SDR
// luma y (the shadow one times the frame's shadow weight), the region's weights
// when it is on, the recovery mode, times the strength.
float reconstruction_gate(float y, float shadow_weight, const CompositeParams& params) noexcept;

// The reconstruction's mattes (RUDRA 1.1 priority 3, 5 Nov 2026), one plane each, in [0, 1],
// for compositing downstream (deliver writes them as <master>.mattes.exr):
//
//   highlight  the highlight prior as the gate applied it: hp (times the region's highlight
//              weight), 0 when the mode excludes highlights, times strength, times the
//              model's recovery mask when Preserve is on; clipped to [0, 1]
//   shadow     the same for the shadow prior
//   region     max of the region's highlight and shadow weights, clipped (only when it is on)
//   changed    1 where the reconstruction (the composite without the grade: no Region EV, no
//              exposure) differs from the corrected baseline in any channel, else 0: exact by
//              construction, so it matches the image bit for bit
//
// With the region on, a pixel whose highlight and shadow mattes are both 0 is the baseline
// exactly (changed 0); tests/test_region.cpp holds that.
struct ReconstructionMattes {
    PlanarBuffer highlight, shadow, changed;
    std::optional<PlanarBuffer> region;
};
// `reconstruction` is composite(sdr, fields, scalars, model, params with no grade), `baseline` the
// corrected baseline for the same params (both what master writing already computes).
ReconstructionMattes reconstruction_mattes(const SdrImage& sdr, const Fields& fields, const FrameScalars& scalars,
                                           const CompositeParams& params, const NetworkLinearImage& reconstruction,
                                           const NetworkLinearImage& baseline);
// RUDRA 1.1 priority 5 (5 Nov 2026): what each pixel of a reconstruction is, and how tightly
// the SDR pins its value.
//
//   0 preserved      bit for bit the corrected baseline: the source, decoded (the original)
//   1 follows        moved less than kChangeStops (0.1 stop) from it
//   2 reconstructed  moved more, where the SDR has detail (compare.hpp: reinterpreted)
//   3 estimated      moved more, where the SDR is clipped or crushed: no information, an
//                    extrapolation (compare.hpp: invented)
//   4 generated      drawn by the AI fill (`generated` > 0), whatever else holds
//
// confidence, in [0, 1], is a constraint score, not a calibrated probability: 1 for classes
// 0 and 1; 1 / (1 + |d|) for 2 (the SDR code still brackets the value), 0.5 / (1 + |d|) for 3
// (the SDR only bounds it from one side), 0 for 4 (plausible, not recovered); d the move in
// stops of max(R, G, B) against the baseline.
enum class PixelClass : std::uint8_t { Preserved = 0, Follows = 1, Reconstructed = 2, Estimated = 3, Generated = 4 };
inline constexpr int kPixelClasses = 5;
struct PixelClassMap {
    int width = 0, height = 0;
    std::vector<std::uint8_t> cls;   // PixelClass per pixel, image order
    PlanarBuffer confidence;         // 1 plane
    std::array<double, kPixelClasses> share{};   // of all pixels, 0..1
};
// `reconstruction` and `baseline` network units (ungraded, as the mattes); `generated` an
// optional one-plane AI fill weight of the same size.
PixelClassMap classify_pixels(const SdrImage& sdr, const NetworkLinearImage& reconstruction,
                              const NetworkLinearImage& baseline, const PlanarBuffer* generated = nullptr);
// The class colours of the regions picture (sRGB codes), over the picture's grey.
inline constexpr std::array<std::array<float, 3>, kPixelClasses> kPixelClassColour{{
    {0.0f, 0.0f, 0.0f},        // preserved: the grey picture only
    {0.0f, 0.0f, 0.0f},        // follows: the grey picture only
    {0.25f, 0.78f, 0.86f},     // reconstructed: the Invented layer's reinterpreted cyan
    {0.92f, 0.30f, 0.86f},     // estimated: the Invented layer's invented magenta
    {0.98f, 0.78f, 0.20f},     // generated: amber
}};

// params without the grade (Region EV bands and exposure), what the mattes compare.
CompositeParams ungraded(CompositeParams params);

// 2^ev, the grade's exposure gain (1 at 0 EV).
double exposure_gain(double ev) noexcept;

// The curve params corrected_baseline takes for a frame under these settings:
// the model's CurveHead output plus the source curve (source_curve.hpp) plus
// the calibration (calibration.hpp, which needs the model's exposure because
// its anchors are in nits), or the reference fit in the calibration's place
// (reference_fit.hpp). Every consumer of the baseline (composite, master,
// measure, the viewer and its probes) goes through this, so they agree on
// what the baseline is.
std::vector<float> baseline_curve_params(const FrameScalars& scalars, const CompositeParams& params, float corpus_ev);
// Row 21b: whether the baseline keeps the shoulder's hue (on, and the Source is the BT.1886 shoulder), and how the SDR
// codes are read. Every consumer passes it to corrected_baseline beside baseline_curve_params.
ShoulderHueKeep shoulder_hue_keep_of(const CompositeParams& params) noexcept;

// The anchor's target (roadmap 3.3; 13 Oct 2026, so the anchor follows the
// Source picker). Below its knee the master's anchor puts each pixel back on
// the light of its SDR code; that light was the sRGB display reading at
// diffuse white whatever the picker said, which undid BT.1886 (the default),
// the calibration and the reference in every anchored master. Now, per 8-bit
// code, log2 of the light the picker's curve with its calibration or
// reference gives that code (diffuse white 1.0, at 0 EV, without the model's
// CurveHead) over the sRGB reading. Empty for unknown and aces with no
// calibration or reference: the sRGB reading as before, every master unchanged.
std::vector<float> anchor_target_knots(const CompositeParams& params);
// log2 of the anchor target's factor over the sRGB reading at `code` (0..1),
// linear between the knots; 0 for empty knots. fp32 as composite.frag.
float anchor_target_log2(float code, std::span<const float> knots) noexcept;

// qualifier_mask for one pixel's Rec.2020 luminance in nits. float32 result,
// exactly as the Python casts it before the gain sums it.
float qualifier_mask(double luma_nits, double low_nits, double high_nits, double softness_stops) noexcept;

// region_ev_gain for one pixel in absolute nits: 2^(sum ev * mask), each
// band's term times its painted weight when `weights` is given (one per band
// index up to kMaxMaskBands, 1 beyond; masks.hpp).
double region_ev_gain(const double rgb_nits[3], std::span<const RegionBand> bands, double softness_stops,
                      const float* weights = nullptr) noexcept;

// The full composite into the network convention (1.0 = 10 000 nits). With a
// grade, Region EV is applied and the result clamped to [0, max_hdr].
// `grade_gain`, when given, receives each pixel's Region EV gain (1 without a
// grade): the live anchor scales its target by it, so a grade survives the
// anchor in the view as it does in the master (ViewParams::grade_gain).
NetworkLinearImage composite(const SdrImage& sdr, const Fields& fields, const FrameScalars& scalars,
                             const ModelConstants& model, const CompositeParams& params,
                             std::vector<float>* grade_gain = nullptr);

}  // namespace rudra
