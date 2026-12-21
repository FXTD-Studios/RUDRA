#pragma once
// The static hold's parity case (11 Oct 2026): a short shot built to reach
// every branch of ShadowSmoother::hold_pixels, and the C++ reference over it.
// rudra-gpu-parity holds shaders/hold.frag (GpuCompositor::hold_sequence) to
// it, frame by frame.
//
// The frame, 64 x 48: the left half still (a gradient), the right half
// panning; the top rows clipped in every frame (the HDR there wanders, by a
// little, then by a lot); a crushed corner; a band clipped in alternate frames
// only. The HDR is a stand-in composite whose exposure flickers, so the hold
// has something to hold. 1.5 row 20: a band whose largest code steps between
// 249 and 251 (across the clip threshold, 2 codes), and the clipped rows,
// reach bright_still_hold.

#include <algorithm>
#include <cmath>
#include <vector>

#include "rudra/core/baseline.hpp"
#include "rudra/core/image.hpp"
#include "rudra/core/video_predict.hpp"

namespace rudra::hold_case {

inline constexpr int kWidth = 64, kHeight = 48, kFrames = 8;
inline constexpr double kRetention = 0.85;

struct Shot {
    std::vector<SdrImage> sdr;
    std::vector<PlanarBuffer> hdr;
};

inline Shot make_shot(bool adaptive = false) {
    Shot s;
    for (int f = 0; f < kFrames; ++f) {
        PlanarBuffer codes(3, kHeight, kWidth), hdr(3, kHeight, kWidth);
        const double flicker = 1.0 + 0.06 * std::sin(1.7 * f);
        for (int y = 0; y < kHeight; ++y)
            for (int x = 0; x < kWidth; ++x) {
                double v = 0.15 + 0.6 * double(x) / kWidth + 0.1 * double(y) / kHeight;   // still
                if (x >= kWidth / 2) v = 0.5 + 0.35 * std::sin(0.4 * (x + 3 * f) + 0.2 * y);   // panning
                const bool clipped = y < 6;
                const bool flashing = y >= 40 && y < 44 && x >= 8 && x < 24 && f % 2 == 1;
                const bool crushed = y >= 44 && x < 8;
                const bool threshold = y >= 30 && y < 34 && x >= 4 && x < 28;   // 1.5 row 20
                if (clipped || flashing) v = 1.0;
                if (crushed) v = 0.01;
                float c[3] = {float(std::clamp(v * 1.02, 0.0, 1.0)), float(v), float(std::clamp(v * 0.95, 0.0, 1.0))};
                if (threshold) {   // largest code 249/255 and 251/255 in turn, the others below it
                    const double top = (f % 2 == 0 ? 249.0 : 251.0) / 255.0;
                    c[0] = float(top);
                    c[1] = float(top * 0.97);
                    c[2] = float(top * 0.93);
                }
                // Near-white noise, partial release and motion. Vary only one
                // channel so that a peak-only implementation fails this check.
                const bool patch = adaptive && y >= 8 && y < 24;
                if (patch) {
                    c[0] = c[1] = c[2] = (y < 16 ? 252.0f : 249.0f) / 255.0f;
                    if (f % 2) c[2] -= float(x % 10) / 255.0f;
                }
                // Uniform RGB flashes test both full and partial adaptive release.
                if (adaptive && y >= 24 && y < 30)
                    c[0] = c[1] = c[2] = (f % 2 ? 255.0f : (x < 32 ? 251.0f : 252.875f)) / 255.0f;
                for (int k = 0; k < 3; ++k) {
                    codes.at(k, y, x) = c[k];
                    // The stand-in composite: the SDR's light, lifted, times the flicker;
                    // in the clipped rows a highlight whose size wanders (little before
                    // frame 4, a lot after).
                    double h = double(srgb_to_linear(c[k])) * 0.0203 * flicker;
                    if (clipped) h = 0.05 * (1.0 + (f < 4 ? 0.01 : 0.6) * std::sin(0.9 * f + 0.1 * x));
                    if (patch) {
                        h = (f % 2 ? 0.12 : 0.06) * (k == 0 ? 1.0 + 0.2 * (f % 3) : 1.0);
                        if (f == 5 && x < 32) h *= x < 16 ? 10.0 : 3.0;
                        if (x == 63 && f == 2) h = 0.0;
                    }
                    hdr.at(k, y, x) = float(h);
                }
            }
        s.sdr.emplace_back(std::move(codes));
        s.hdr.push_back(std::move(hdr));
    }
    return s;
}

// What the viewer's hold computes, on the CPU: the SDR's Rec.709 luma and
// largest code, its linear light by the sRGB curve, then hold_pixels.
inline std::vector<PlanarBuffer> reference(const Shot& s, double retention = kRetention, bool bright_still = false, bool adaptive = false) {
    ShadowSmoother sm(retention, 0.15, true, bright_still);
    std::vector<PlanarBuffer> out;
    for (std::size_t f = 0; f < s.sdr.size(); ++f) {
        const PlanarBuffer& c = s.sdr[f].buffer();
        auto [luma, peak] = source_code_luma(c, "rec709");
        if (adaptive) {
            const auto linear = source_luminance(c, "rec709", "rec709");
            out.push_back(sm.hold_pixels(std::move(luma), std::move(peak), linear, s.hdr[f], &c));
            continue;
        }
        std::vector<double> linear(c.plane_size());
        for (std::size_t i = 0; i < linear.size(); ++i)
            linear[i] = 0.2126 * double(srgb_to_linear(c.plane(0)[i])) + 0.7152 * double(srgb_to_linear(c.plane(1)[i])) +
                        0.0722 * double(srgb_to_linear(c.plane(2)[i]));
        out.push_back(sm.hold_pixels(std::move(luma), std::move(peak), linear, s.hdr[f]));
    }
    return out;
}

}  // namespace rudra::hold_case
