#pragma once
// RUDRA 1.5 (4 Dec 2026, design audit, approved by Ahmed): the dead pixel fixer. A camera sensor's broken photosites
// sit at the same place in every frame of a shot, whatever the scene does: a hot pixel is always bright, a stuck
// pixel is always one or two channels full, a dead pixel is always black. The finder reads a few frames spread over
// the shot and keeps only the pixels that stand out from their surroundings in (almost) all the frames that could
// show them; a scene's own specular glint or star moves, or goes, and is not kept.
//
// 5 Dec 2026 (accuracy review, docs/DEAD_PIXELS_ACCURACY_2026-12-05.md): measured on the D:\video masters with faults
// planted on a simulated sensor and delivered five ways, the 4 Dec finder found about half of what a viewer would see:
// - A frame whose surroundings were dark did not count, though a hot pixel shows best on black. Whether a frame could
//   show a fault is now decided per channel and per direction (up needs room above, down needs light to fall from).
// - A sensor fault is seldom one pixel in a delivered file: the debayer spreads a photosite over about 3 x 3 pixels,
//   4:2:0 chroma over 2 x 2, a web codec over 5 x 5, and two broken photosites side by side are common. Each pixel is
//   now measured against the ring of 16 pixels two away (and, past a smear, the 24 three away), which such a spot does
//   not reach; the threshold is a code floor, three times the ring's spread or four times the frame's own noise at
//   that level, whichever is largest.
// - The fix took out only the pixel at the centre, leaving the debayer's coloured halo. A fault is now a small spot: the
//   pixels that stood out, plus the neighbours that lean the same way on average over the frames read (`mask`), and the
//   fix fills the whole spot from the pixels around it.
// - A small light that stays put in the scene looks the same as a hot pixel. Such a spot is kept with a doubt (its
//   surroundings do not move, or it is one of a group) and the app leaves it out of the fix until the user ticks it; in
//   a locked-off shot only pixel-sharp spots are kept (the 4 Dec test), and when even those crowd, crowded() says the
//   finder cannot tell.
//
// Display codes, 0-1, planar RGB (PlanarBuffer, 3 channels), as the app decodes a frame.
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "rudra/core/image.hpp"

namespace rudra {

enum class DeadPixelKind : std::uint8_t { Hot = 0, Stuck = 1, Dead = 2 };

// A spot the finder keeps but cannot tell from the scene:
// - StillArea: its surroundings did not move over the frames read (a locked-off shot, a dashboard in a moving car, the
//   far end of a tunnel the camera flies down), so a small light there stays put too and looks just the same;
// - Group: two or more others stood out within 32 pixels of it (a string of lights, a far city); a sensor's broken
//   photosites are few and scattered.
enum class DeadPixelDoubt : std::uint8_t { None = 0, StillArea = 1, Group = 2, Review = 3 };

// The 7 x 7 square around a fault, row by row from (-3,-3): bit (dy + 3) * 7 + (dx + 3). The centre alone is bit 24.
constexpr int kDeadPixelMaskBits = 49;
constexpr std::uint64_t kDeadPixelCentre = std::uint64_t(1) << 24;
constexpr std::uint64_t kDeadPixelMaskAll = (std::uint64_t(1) << kDeadPixelMaskBits) - 1;

struct DeadPixel {
    int x = 0, y = 0;                 // in the frame's own pixels: the spot's strongest pixel
    DeadPixelKind kind = DeadPixelKind::Hot;
    float r = 0, g = 0, b = 0;        // its mean codes over the frames it stood out in (what it shows)
    int frames = 0;                   // in how many of the frames read it stood out
    std::uint64_t mask = kDeadPixelCentre;   // the pixels of the spot the fix fills (7 x 7 around x, y)
    DeadPixelDoubt doubt = DeadPixelDoubt::None;   // why a small light in the scene could look the same (the user's call)
    bool by_hand = false;             // 5 Dec 2026: added by the user on the Dead pixels page (a click), not found
    int spot_pixels() const noexcept;        // how many pixels the mask holds
};

struct DeadPixelOptions {
    float floor = 0.05f;         // the least a channel must stand from its ring's median, in codes (about 13 of 255)
    float spread = 3.0f;         // ...and that many times the ring's spread (the middle half of its 16 values)
    float noise = 4.0f;          // ...and that many times the frame's noise at that level (NoiseTable, dead_pixels.cpp)
    double share = 0.9;          // of the frames that could show it, this share must have (12 read: 11)
    int min_frames = 3;          // fewer frames that could show it: nothing is called dead (a frame cannot tell a glint)
    double min_shown = 0.5;      // ...nor with fewer than this share of the frames read able to show it
    int max_spot = 5;            // a spot wider or taller than this is the scene's (a line, a letter, an edge)
    std::size_t max_pixels = 512;   // more spots than this: a frame of noise, not a sensor; the finder says none
    float still_scene = 0.004f;  // the frames read differ less than this (mean code, 8 x 8 blocks): the camera is still
    float still_ratio = 0.4f;    // a spot's surroundings change less than this share of their texture: they are still
    float flat_window = 0.008f;  // ...unless they have less texture than this (codes): then the shot's motion decides
    int group_radius = 32;       // others within this many pixels make a spot one of a group (DeadPixelDoubt::Group)
};

// 5 Dec 2026: the spot a user points at (a click on the Dead pixels page, on a frame of the shot): the pixel within
// `radius` of (x, y) that stands furthest from the ring two away (any channel, 0.05 code at least), with the neighbours
// that lean the same way at half its lean or more. nullopt when nothing there stands out. by_hand is set; frames 0.
std::optional<DeadPixel> dead_pixel_at(const PlanarBuffer& rgb, int x, int y, int radius = 3);

// One frame's candidates, one byte a pixel (row-major, width x height): 0 where the frame cannot show a fault in any
// channel, kDeadPixelTested where it could and did not, kDeadPixelTested + 1 + DeadPixelKind where it stood out.
constexpr std::uint8_t kDeadPixelTested = 1;
std::vector<std::uint8_t> dead_pixel_candidates(const PlanarBuffer& rgb, const DeadPixelOptions& o = {});

// Accumulates frames of one shot (all the same size) and gives the spots that stood out in enough of them.
class DeadPixelFinder {
public:
    explicit DeadPixelFinder(DeadPixelOptions o = {}) : o_(o) {}
    // false when the frame is not the size of the first one, or 250 frames were read already (it is not counted).
    bool add(const PlanarBuffer& rgb);
    int frames() const noexcept { return frames_; }
    int width() const noexcept { return w_; }
    int height() const noexcept { return h_; }
    std::vector<DeadPixel> result() const;
    // How much the frames read differ (mean code change of 8 x 8 block means between frames read in turn, the median).
    // Under `still_scene` the camera did not move and nothing in the scene did either: a small light that stays put
    // then looks just like a hot pixel, and the app says so beside what it found.
    double scene_motion() const noexcept;
    bool scene_still() const noexcept { return frames_ >= 2 && scene_motion() < o_.still_scene; }
    // The last result() found more spots than max_pixels and said none: a still shot (every small light in it stays
    // put) or a noisy one. The app says the finder cannot tell, rather than that there is nothing.
    bool crowded() const noexcept { return crowded_; }
    // 10 Dec 2026 (the Dead pixels page's Stands out view): for each pixel, in how many of the frames read it stood out
    // of its ring in some channel (above or below; 0-255), width x height, row-major. Empty before any frame.
    std::vector<std::uint8_t> stood_out_counts() const;

private:
    DeadPixelOptions o_;
    int w_ = 0, h_ = 0, frames_ = 0;
    // A pixel's counts, per channel: frames it stood above / below its ring, frames that could show it above / below.
    bool still_at(int x, int y) const;
    std::vector<DeadPixel> spots(bool sharp_only) const;
    mutable bool crowded_ = false;
    std::vector<std::uint8_t> up_hit_, up_test_, dn_hit_, dn_test_;   // 3 a pixel
    std::vector<std::uint8_t> up_sharp_, dn_sharp_;   // 3 a pixel: frames it passed the sharp test too (a still shot)
    std::vector<std::int16_t> resid_;            // 3 a pixel: the sum of (pixel - ring median), 1/128 code
    std::vector<std::uint16_t> shown_;           // 3 a pixel: the sum of its 8-bit codes over the frames it stood out in
    std::vector<std::uint8_t> shown_n_;          // ...and how many
    std::vector<float> blocks_prev_;             // 8 x 8 block means of the last frame (for scene_motion)
    std::vector<float> motion_;
    std::vector<std::vector<float>> small_;      // quarter-size luma of the first 32 frames (for still_at)
};

// Fixes the spots in place: every pixel of each spot's mask, each channel from the median of the pixels around it that
// are in no spot (5 x 5, or 7 x 7 where too few are left). `pixels` are in the frame's own coordinates of size
// (src_width x src_height); a frame of another size (a preview fitted to 1600, a proxy) takes them scaled, and is fixed
// only where the scaled pixel still lands on one pixel's worth. Returns how many spots it changed.
int fix_dead_pixels(PlanarBuffer& rgb, std::span<const DeadPixel> pixels, int src_width = 0, int src_height = 0);

// 10 Dec 2026 (the Dead pixels page, approved design): what each spot looked like in each frame the finder read, so the
// page can show the evidence: the spot staying put while the picture under it changes.
constexpr int kDeadPixelPatch = 15;   // the patch: 15 x 15 pixels round the spot
struct DeadPixelTrace {
    int channel = 1;                               // the channel the spot is told by (its brightest, or green for black)
    std::vector<std::vector<std::uint8_t>> patch;  // per frame: 15 x 15 RGB 8-bit codes, row-major, centred on the spot
    std::vector<float> code, ring;                 // per frame: the spot's code in `channel` and its ring's median (0-1)
    std::vector<std::uint8_t> stood;               // per frame: 1 where it stood clear of its ring (the finder's floor,
                                                   // or three times the ring's spread, whichever is larger)
};
// One frame (the size the spots are in) added to each spot's trace: `traces` is resized to `spots`.
void add_dead_pixel_traces(const PlanarBuffer& rgb, std::span<const DeadPixel> spots, std::vector<DeadPixelTrace>& traces,
                           float floor = 0.05f);

const char* dead_pixel_kind_name(DeadPixelKind k) noexcept;   // "Hot pixel", "Stuck pixel", "Dead pixel"
// "", "Its surroundings do not move: it could be a small light in the scene", "One of a group: it could be lights in
// the scene"
const char* dead_pixel_doubt_text(DeadPixelDoubt d) noexcept;

// A list as JSON text and back (the project and the app's per-shot memory keep it):
// [{"x":..,"y":..,"k":0,"r":..,"g":..,"b":..,"n":..,"m":..,"d":..,"u":1}] ("m", the spot, is left out for a single
// pixel, "d", the doubt, when there is none, "u" when not added by hand; a list written before 5 Dec 2026 has neither and reads as single, sure pixels).
std::string dead_pixels_json(std::span<const DeadPixel> pixels);
std::vector<DeadPixel> dead_pixels_from_json(const std::string& text);

}  // namespace rudra
