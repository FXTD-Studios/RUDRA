#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace rudra {

// G02 amendment 21. A window contains up to two samples on either side of
// the current frame, clipped at shot boundaries. All spans are read-only.
using ShadowPixel = std::array<std::uint16_t, 3>;
struct ShadowFrameView {
    std::span<const ShadowPixel> rgb16;
    std::span<const std::uint8_t> limited_y;
    std::span<const ShadowPixel> pq16;
};

double shadow_nits(std::uint16_t code);

class ShadowPatchFilter {
public:
    std::vector<ShadowPixel> apply(std::span<const ShadowFrameView> window,
                                   std::size_t current, int width, int height);
private:
    int width_ = 0, height_ = 0;
    std::vector<double> base_, filtered_;
    std::vector<std::uint8_t> life_;
};

}  // namespace rudra
