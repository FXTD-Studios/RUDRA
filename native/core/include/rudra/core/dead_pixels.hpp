#pragma once
// RUDRA 1.5 (4 Dec 2026, design audit, approved by Ahmed): the dead pixel fixer. A camera sensor's broken photosites
// sit at the same place in every frame of a shot, whatever the scene does: a hot pixel is always bright, a stuck
// pixel is always one or two channels full, a dead pixel is always black. The finder reads a few frames spread over
// the shot and keeps only the pixels that stand out from their 8 neighbours in (almost) all of them; a scene's own
// specular glint or star moves, or goes, and is not kept. The fix takes each kept pixel from the median of its
// neighbours (other kept pixels left out), so the picture around it is never touched.
//
// Display codes, 0-1, planar RGB (PlanarBuffer, 3 channels), as the app decodes a frame.
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "rudra/core/image.hpp"

namespace rudra {

enum class DeadPixelKind : std::uint8_t { Hot = 0, Stuck = 1, Dead = 2 };

struct DeadPixel {
    int x = 0, y = 0;                 // in the frame's own pixels
    DeadPixelKind kind = DeadPixelKind::Hot;
    float r = 0, g = 0, b = 0;        // its mean codes over the frames read (what it shows)
    int frames = 0;                   // in how many of the frames read it stood out
};

struct DeadPixelOptions {
    float step = 0.22f;          // how far a channel must stand above (or below) its neighbours' median, in codes
    float spread = 3.0f;         // ...and that many times its neighbours' own range (a pixel in fine texture is left)
    double share = 0.8;          // of the frames read that could show it (not black, not white around it), this share
    int min_frames = 3;          // fewer frames read: nothing is called dead (one frame cannot tell a pixel from a glint)
    std::size_t max_pixels = 512;   // a frame of noise is not a sensor: more than this, the finder says none
};

// One frame's candidates, one byte a pixel (row-major, width x height): 0 where the frame cannot show a fault (its
// neighbours black, or white), kDeadPixelTested where it could and did not, kDeadPixelTested + 1 + DeadPixelKind
// where it stood out.
constexpr std::uint8_t kDeadPixelTested = 1;
std::vector<std::uint8_t> dead_pixel_candidates(const PlanarBuffer& rgb, const DeadPixelOptions& o = {});

// Accumulates frames of one shot (all the same size) and gives the pixels that stood out in enough of them.
class DeadPixelFinder {
public:
    explicit DeadPixelFinder(DeadPixelOptions o = {}) : o_(o) {}
    // false when the frame is not the size of the first one (it is not counted).
    bool add(const PlanarBuffer& rgb);
    int frames() const noexcept { return frames_; }
    int width() const noexcept { return w_; }
    int height() const noexcept { return h_; }
    std::vector<DeadPixel> result() const;

private:
    DeadPixelOptions o_;
    int w_ = 0, h_ = 0, frames_ = 0;
    std::vector<std::uint16_t> hits_, tested_;   // frames it stood out in; frames that could show it
    std::vector<std::uint16_t> kind_hits_;       // 3 a pixel: Hot, Stuck, Dead
    std::vector<float> sum_;                     // 3 a pixel, only where hit (indexed like hits_ x 3)
};

// Fixes the pixels in place: each channel from the median of its 8 neighbours that are not in `pixels`. `pixels`
// are in the frame's own coordinates of size (src_width x src_height); a frame of another size (a preview fitted to
// 1600, a proxy) takes them scaled, and is fixed only where the scaled pixel still lands on one pixel's worth.
// Returns how many pixels it changed.
int fix_dead_pixels(PlanarBuffer& rgb, std::span<const DeadPixel> pixels, int src_width = 0, int src_height = 0);

const char* dead_pixel_kind_name(DeadPixelKind k) noexcept;   // "Hot pixel", "Stuck pixel", "Dead pixel"

// A list as JSON text and back (the project and the app's per-shot memory keep it): [{"x":..,"y":..,"k":0,...}]
std::string dead_pixels_json(std::span<const DeadPixel> pixels);
std::vector<DeadPixel> dead_pixels_from_json(const std::string& text);

}  // namespace rudra
