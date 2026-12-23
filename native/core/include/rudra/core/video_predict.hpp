#pragma once
// The pure parts of the video predictor (Phase 4, step 3): rudra/video.py
// Predictor.predict before and after the network, and ShadowSmoother. All in
// float32 as the Python's tensors are; the smoother's weight is a Python float
// (double). The network itself runs through infer (engine/video_predictor).

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rudra/core/color.hpp"
#include "rudra/core/image.hpp"
#include "rudra/platform/result.hpp"

namespace rudra {

// rudra.sdr2hdr.canonicalize_sdr: code values in the clip's transfer and range
// to the model's canonical sRGB code ("srgb", "rec709", "gamma22", "gamma24";
// "full" or "limited").
Result<PlanarBuffer> canonicalize_sdr(const PlanarBuffer& rgb, std::string_view transfer, std::string_view range);

// linear_to_srgb(M @ srgb_to_linear(x)) with M = rgb_to_rgb_matrix(src,
// Rec.2020) in float32, as the predictor does when the primaries are not 2020.
PlanarBuffer srgb_code_to_rec2020(const PlanarBuffer& code, Primaries src);

// F.interpolate(x, size, mode="area"): adaptive average pooling.
PlanarBuffer area_resize(const PlanarBuffer& x, int height, int width);

// torch.linspace(start, end, steps) in float32, as the CPU kernel computes it.
std::vector<float> torch_linspace(float start, float end, int steps);

// Scalar smoothing within a shot that resets at hard cuts; never blends
// pixels. update() decides whether the frame starts a shot and smooths the
// shadow weight; hold() smooths any other per-frame value (the residual
// scale, the curve, the anchor's hold) with the same retention, reset at the
// same cuts (rudra/video.py ShadowSmoother.hold, 10 Oct 2026). update() first.
class ShadowSmoother {
public:
    explicit ShadowSmoother(double retention = 0.0, double cut_threshold = 0.15, bool static_hold = false,
                            bool bright_still_hold = false)
        : retention_(retention), cut_threshold_(cut_threshold), static_hold_(static_hold),
          bright_still_hold_(bright_still_hold) {}
    // (the weight to use, whether this frame starts a new shot)
    std::pair<double, bool> update(const PlanarBuffer& thumbnail, double weight);
    std::vector<double> hold(const std::string& key, const std::vector<double>& value);
    double hold(const std::string& key, double value) { return hold(key, std::vector<double>{value})[0]; }
    // The static hold (rudra/video.py ShadowSmoother.hold_pixels): where the
    // source pixel is still from the frame before, the HDR's gain over it
    // (luminance ratio) is held with the same retention; where it moved, or
    // at a cut, the frame is its own. Where the source is clipped in both
    // frames (largest code >= kStaticClipped) the HDR's own change decides; a
    // pixel clipped in one frame only, a crushed one (<= kStaticCrushed) and
    // one whose HDR is negative are never held. `luma`,
    // `peak`: the decoded frame's luma and largest code (source_code_luma);
    // `linear`: its luminance (source_luminance); `hdr`: 3 x h x w network
    // units. Off (or retention 0): `hdr` unchanged.
    // bright_still_hold (1.5 row 20, configs/experiments/row20_bright_still_hold_1_5.json): a pixel bright in
    // either frame (largest code >= kStaticClipped) whose largest code moved by at most kStaticBrightStill is
    // held as a still pixel, released only by the HDR's own change from kStaticBrightHdrStill to
    // kStaticBrightHdrMoved; every other pixel is held as without it.
    // Optional decoded RGB for adaptive highlight release. A change in any channel
    // releases the hold even if the source luma and peak stay constant.
    PlanarBuffer hold_pixels(std::vector<double> luma, std::vector<double> peak, const std::vector<double>& linear,
                             const PlanarBuffer& hdr, const PlanarBuffer* adaptive_rgb = nullptr);
    bool static_hold() const noexcept { return static_hold_; }
    bool bright_still_hold() const noexcept { return bright_still_hold_; }
    double retention() const noexcept { return retention_; }
    double cut_threshold() const noexcept { return cut_threshold_; }

private:
    double retention_, cut_threshold_;
    PlanarBuffer previous_, previous_rgb_, held_chroma_;
    bool has_weight_ = false;
    double weight_ = 0.0;
    std::map<std::string, std::vector<double>> held_;
    bool static_hold_ = false;
    bool bright_still_hold_ = false;
    std::vector<double> pixel_luma_, pixel_peak_, pixel_gain_, pixel_yh_;   // hold_pixels' state; empty: none
};

// hold_pixels' thresholds: the source's luma code change (3x3 mean) under
// which a pixel is still and over which it moved, and the gain's floors.
inline constexpr double kStaticStill = 1.5 / 255.0, kStaticMoved = 6.0 / 255.0;
inline constexpr double kStaticSdrFloor = 1e-4, kStaticHdrFloor = 1e-6;
inline constexpr double kStaticClipped = 0.98, kStaticCrushed = 0.02;
// Inside highlights clipped in both frames the HDR's own change decides (EV,
// 3x3 mean of |dlog2|): held under kStaticHdrStill, its own over kStaticHdrMoved.
inline constexpr double kStaticHdrStill = 0.05, kStaticHdrMoved = 0.25;
// 1.5 row 20 (bright_still_hold): the reach, a largest code that moved by at most 2 codes (the flicker gate's own
// 'still'; 1e-6 for the rounding of k/255), and the HDR's own change that releases such a pixel (EV, 3x3 mean).
inline constexpr double kStaticBrightStill = 2.0 / 255.0 + 1e-6;
inline constexpr double kStaticBrightHdrStill = 0.25, kStaticBrightHdrMoved = 0.50;
// Whether exports and playback hold bright still pixels: off until row 20's gate passes.
inline constexpr bool kBrightStillHoldDefault = false;

// G02's short shadow filter (RC1, 19 Dec 2026; tools/t3/shadow_fir.py ShadowHistory, configs/experiments/
// g02_shadow_fir_1_5.json). In the shadows (largest code > 0.02 and < 64/255) a pixel whose decoded SDR codes are
// identical to the frame before takes the mean of its log2 HDR luminance over that run of frames, at most three
// (this one and two before), all channels scaled by the same gain. A frame whose luminance differs by more than 0.5
// stop from an earlier one ends the run there; a cut, a new shot or a change of size empties the history. Only
// shadow pixels the source shows as unchanged are touched, so a change in the source is followed at once.
class ShadowCodeFilter {
public:
    // `codes`: 3 x h x w full-range SDR code values in [0, 1] (rgb_from_frame); `hdr`: 3 x h x w linear Rec.2020
    // (any scale). Returns the filtered `hdr`; `changed`, when given, gets the number of pixels it changed.
    PlanarBuffer apply(const PlanarBuffer& codes, const PlanarBuffer& hdr, bool cut, std::size_t* changed = nullptr);
    void reset() { history_.clear(); }

private:
    struct Frame {
        int height = 0, width = 0;
        std::vector<float> code;      // 3 planes, as given
        std::vector<double> log;      // log2(max(Y, 1e-12))
        std::vector<std::uint8_t> positive;
    };
    std::vector<Frame> history_;      // oldest first, at most two
};
inline constexpr double kShadowFilterLow = 0.02, kShadowFilterHigh = 64.0 / 255.0, kShadowFilterSpan = 0.5;

// exp(-1/(fps*seconds)), the retention of a hold with that time constant; 0
// for 0 seconds. `fps` as ffprobe gives it ("24", "30000/1001").
double retention_for(std::string_view fps, double seconds);

// The flicker measure (rudra/video.py, 10 Oct 2026): the mean log2 of a 36x64
// area thumbnail of a luminance plane (1.0 = diffuse white, floored at 2^-10).
// A frame's flicker is |dEV(HDR) - dEV(source)| from the frame before, not
// scored at a cut.
inline constexpr int kExposureThumbHeight = 36, kExposureThumbWidth = 64;
double exposure_ev(std::span<const double> luminance, int height, int width);
// The thumbnail's cells as log2 (row-major, 36 x 64); exposure_ev is their mean.
std::vector<double> exposure_cells(std::span<const double> luminance, int height, int width);
// The decoded frame (full-range code in the clip's transfer, "srgb", "rec709",
// "gamma22", "gamma24"; primaries "rec709" or "rec2020") as linear luminance.
std::vector<double> source_luminance(const PlanarBuffer& rgb, std::string_view transfer, std::string_view primaries);
// The decoded frame's luma and largest channel in code values (the static
// hold's still/moved and clipped tests).
std::pair<std::vector<double>, std::vector<double>> source_code_luma(const PlanarBuffer& rgb, std::string_view primaries);
// An HDR frame in network units (1.0 = 10 000 nits, Rec.2020) as luminance
// relative to diffuse white.
std::vector<double> hdr_luminance(const PlanarBuffer& hdr);

// The size of the thumbnail the cut detector compares.
inline constexpr int kCutThumbHeight = 36, kCutThumbWidth = 64;

// The video path's tile origins along one axis: every size - overlap, the last
// moved back to end at the edge.
std::vector<int> video_tile_starts(int length, int size, int overlap);

// The feather for a tile at (y, x) of (th, tw) in a frame of (h, w): th x tw,
// row-major, (wy[:, None] * wx[None, :]) with linear ramps from 0.001 to 1 on
// the sides that have a neighbour.
std::vector<float> video_tile_blend(int y, int x, int th, int tw, int h, int w, int overlap);

}  // namespace rudra
