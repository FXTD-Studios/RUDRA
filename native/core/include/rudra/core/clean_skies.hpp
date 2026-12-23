#pragma once
// RUDRA 1.5 Step 15 (3 Dec 2026): clean skies. An 8-bit SDR's steps and its codec's noise become visible bands once
// the expansion stretches them. The analytic route cleans the 8-bit SDR in float before the Source curve
// (deband; on lossy video also a light temporal denoise) and the 10-bit video writers dither the master.
// Chosen on the training pairs' train and val splits and gated on the ten check shots, re-encoded test clips and
// Netflix Meridian (configs/experiments/step15_clean_skies_1_5.json, frozen 3 Dec 2026): banding far lower,
// detail unchanged, flicker lower on every check shot. The reference is tools/step15_clean.py; the tests hold this
// file to it. Every stage at strength 0 returns its input bit for bit.
#include <cstdint>
#include <string_view>
#include <vector>

#include "rudra/core/image.hpp"

namespace rudra {

// The frozen choice.
inline constexpr double kCleanSkiesTau = 1.5;        // deband: acts where the picture moves by less than 1.5 codes
inline constexpr int kCleanSkiesRadius1920 = 16;     // its window's radius at 1920 wide, scaled with the width
inline constexpr double kCleanSkiesTemporal = 0.5;   // temporal denoise strength s (lossy video only)
inline constexpr double kCleanSkiesSigma = 1.5;      // codes: a change this size is half kept

// The deband radius for a picture `width` pixels wide: max(2, round(16 * width / 1920)).
int clean_skies_radius(int width) noexcept;

// Deband (gradfun-style), in place, per channel, on an SDR in 0..1 (code / 255): m = the mean over the
// (2r + 1)^2 square around each pixel (mirrored at the borders, edge pixel repeated); x += (m - x) w with
// w = (1 - |m - x| / tau)^2 clipped to 0..1, tau in 8-bit codes; then clipped to 0..1. tau <= 0: untouched.
void deband_sdr(PlanarBuffer& rgb01, double tau_codes, int radius);

// The temporal denoise for lossy video: y = y' + (x - y')(1 - s exp(-(d / sigma)^2)), d = |x - y'| in codes, per
// pixel and channel, y' the previous output. The first frame, a reset (a cut) and a new size pass unchanged.
class TemporalClean {
public:
    explicit TemporalClean(double s = kCleanSkiesTemporal, double sigma = kCleanSkiesSigma) : s_(s), sigma_(sigma) {}
    void reset() noexcept { prev_.clear(); }
    void apply(PlanarBuffer& rgb01);   // in place, 0..1

private:
    double s_, sigma_;
    int c_ = 0, h_ = 0, w_ = 0;
    std::vector<double> prev_;
};

// The whole SDR pass of the frozen choice: deband always, the temporal denoise when `temporal` is given.
// For an 8-bit source only (the caller decides; a deeper source has no 8-bit steps).
void clean_skies_sdr(PlanarBuffer& rgb01, TemporalClean* temporal = nullptr);

// After debanding, restore coherent local extrema from the untouched RGB codes.
void restore_line_texture(PlanarBuffer& clean, const PlanarBuffer& source);

// True for an 8-bit pixel format as ffprobe names it (yuv420p, yuvj420p, nv12, rgb24, gray...); false for a deeper or
// float one (yuv420p10le, p010le, gbrp16le, rgb48be, gray12le, gbrpf32le...) and for none ("").
bool eight_bit_pixel_format(std::string_view pix_fmt) noexcept;

// Triangular dither in output codes (-1..+1) for pixel (y, x) of frame `frame`, from a hash: the same input gives
// the same output. tools/step15_clean.py tpdf((h, w), frame) at [y, x].
double clean_skies_tpdf(std::uint32_t frame, std::uint32_t y, std::uint32_t x, std::uint32_t salt = 0) noexcept;

// The writers' dither: the same noise added to R, G and B of the 0..1 code planes (PQ, HLG or log), `step` being
// one output Y' code in those units (1 / 876 for 10-bit limited range). R, G and B move together, so after the
// encoder's BT.2020 matrix Y' carries exactly this triangular dither and Cb, Cr none. Clipped to 0..1.
void dither_code_planes(PlanarBuffer& code01, std::uint32_t frame, double step);
inline constexpr double kDither10BitLimitedStep = 1.0 / 876.0;

}  // namespace rudra
