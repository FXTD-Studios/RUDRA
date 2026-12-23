#pragma once
// Reflection (Specular / Veil) layer, region-first (4 Dec 2026; research/reflection_sep, PORT_PLAN.md).
//
// A reflection on glass ADDS light on top of what is under it. Inside a region the colorist marks (the
// OFX mask clip, a window, the app's region tools), the scene-linear master is split into
//
//     master = Base + Specular        Base: what is under the glass, Specular: the reflection
//
// and the reflection can be dimmed without turning into a flat grey patch:
//
//     Reflection k:   out = master - (1 - k) * Specular            (k = 1: the master, bit for bit)
//     Glass at EV:    out = 2^EV * (Base + k_eff * S_glass),  k_eff = 2^(falloff * EV) for EV < 0
//                     (EV = 0: the master, bit for bit; EV > 0 and outside the region: plain Exposure)
//
// Base = master - S, S = the region's smooth lower envelope above the dial's own floor (a reflection is smooth;
// what it sits on has texture). Where the source's codes can no longer carry the dial's contrast (the code step
// of the picked Source curve, at the source's real bit depth, is larger than the detail the surroundings show),
// nothing is left under the reflection: Base there is a smooth continuation of the surroundings plus grain, and
// the `generated` matte says so (as AI fill's "what AI drew"). Outside the region Base is the master bit for bit.
//
// Not automatic on purpose: a smooth bright additive layer is also fog glow, fire, sky and light sources
// (reflection_survey, 4 Dec 2026: 001 / 004 were taken for reflections). The region decides where it acts.
//
// Any shot: radii scale with the frame height (the prototype's are at 1080); levels are relative to the region's
// own median and its surroundings' p90 (exposure-invariant); the code step follows the Source curve and the bit
// depth. Frame mode (this file): one frame at a time. Shot mode (real pixels borrowed from other frames, the
// temporal filter) builds on these layers: PORT_PLAN.md stage 2 / 3b / 3c.
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "rudra/core/image.hpp"
#include "rudra/core/source_curve.hpp"

namespace rudra {

using SceneImage709 = Image<space::SceneLinear709>;

// Unmodified last source plus its measurement. No invented pixels are
// retained as evidence. Each sequential render owns a separate history.
struct ReflectionHistory {
    SceneImage709 source;
    std::vector<float> top;
    int index = -1;
};

struct ReflectionSettings {
    // Dial contrast that still counts as "there": a share of the p90 level just outside the region
    // (0.644 x 0.0776 = 0.05 scene-linear on the 002 test, the prototype's SIGMA_DIAL).
    float detail = 0.644f;
    // Glass: stops of reflection lost per stop of exposure taken away (2: the reflection falls 3 stops a stop).
    float glass_falloff = 2.0f;
    // Glass: how much the lost core climbs towards its spine, stops (a light, not a flat plateau).
    float rise_stops = 1.5f;
    // Veil noise: smooth the recovered Base under a strong veil (the master's code noise the veil hid), 0..1.
    float denoise = 1.0f;
    // Experimental soft limit on subtracting a veil from textured, non-clipped glass.
    bool protect_shadows = false;
    bool full_removal = false;
    ReflectionHistory* history = nullptr;
    int frame = 0;
};

// What the source's codes are: `top` = max(R, G, B) code per pixel in [0, 1] at `bits` (8, 10, 12, 16).
struct ReflectionSource {
    const float* top = nullptr;
    int bits = 8;
    SourceCurve curve = SourceCurve::Bt1886Shoulder;
    bool own_codes = false;   // source_curve_params' own_codes: video codes read as BT.709 codes
};

struct ReflectionReadout {
    double region_pct = 0.0;      // share of the frame inside the region (weight > 0.5)
    double recovered_pct = 0.0;   // share of the region whose Base comes from the master's own pixels
    double borrowed_pct = 0.0;    // share of the region taken from other frames that saw it (Shot mode)
    double generated_pct = 0.0;   // share of the region where nothing was left (generated > 0.5)
    double reflection_pct = 0.0;  // share of the region where the reflection is at least half the pixel
};

struct ReflectionLayers {
    int width = 0, height = 0;
    PlanarBuffer base;                // 3 x height x width, scene-linear; == master outside the region
    std::vector<float> region;        // the region used, 0..1
    std::vector<float> generated;     // 0..1: Base invented there (smooth continuation + grain)
    ReflectionReadout readout;
    bool empty() const noexcept { return base.empty(); }
};

// The linear step one code makes at `code01` (0..1) for a `bits`-bit source read through `curve`:
// scene(code + 1 code) - scene(code). Scene-linear, diffuse white 1.0.
float source_code_step(SourceCurve curve, float code01, int bits, bool own_codes = false) noexcept;

// Split `master` inside `region` (width x height weights 0..1; empty = no region: Base = master).
// `seed`: the grain's seed (the frame number), so a frame renders the same twice.
ReflectionLayers separate_reflection(const SceneImage709& master, const ReflectionSource& source,
                                     const std::vector<float>& region, const ReflectionSettings& settings,
                                     std::uint32_t seed);

// out = master - (1 - k) * (master - base). k >= 1 (and an empty layer set) copies the master unchanged.
SceneImage709 apply_reflection(const SceneImage709& master, const ReflectionLayers& layers, float k);

// Exposure EV with the reflection following it like glass, on top of the Reflection slider k. EV = 0: apply_reflection
// (k = 1: the master unchanged); EV > 0: that * 2^EV; EV < 0: 2^EV * (Base + k_eff * S_glass), k_eff = k * 2^(falloff * EV),
// the lost core rising rise_stops towards its spine and faded in with (1 - k_eff). Outside the region: plain Exposure.
SceneImage709 apply_glass(const SceneImage709& master, const ReflectionLayers& layers, float ev,
                          const ReflectionSettings& settings, float k = 1.0f);

// ---- Shot mode -------------------------------------------------------------------------------------------------
// The dial moves under the reflection (or the reflection over it), so a spot lost in one frame is often seen in
// another. Shot mode tracks the dial outside the region (a similarity per frame), takes a lost pixel from the
// frames that saw it (one resample from each source frame), fills only what no frame saw (one continuation of the
// all-frame mean, so it is fixed to the dial and cannot crawl), then filters Base over +-4 frames along the dial's
// motion (robust weights keep moving parts) and puts dial-level grain back. Frames come from `frame(i)` (asked
// twice each: once to analyse, once to write) and go to `out(i, layers)` in order.

// x_to = A * [x_from, y_from, 1]: a 2 x 3 affine, row major, full-resolution pixel coordinates.
using DialMotion = std::array<double, 6>;

// How the picture outside `exclude` (weights > 0.05 are left out: the region) moved from `from` to `to`:
// a similarity (shift, rotation, scale), robust to small moving parts. Identity if there is too little to track.
DialMotion estimate_dial_motion(const SceneImage709& from, const SceneImage709& to, const std::vector<float>& exclude);

struct ReflectionShotFrame {
    SceneImage709 master;
    std::vector<float> top;      // max(R, G, B) code, 0..1
    std::vector<float> region;   // 0..1
};

struct ReflectionShotReport {
    std::vector<DialMotion> dial_steps;   // frame i-1 -> i (identity for frame 0)
    double borrowed_pct = 0.0;            // mean over frames, share of the region
    double generated_pct = 0.0;
};

// `codes`: bits, curve and own_codes of the source (its `top` is ignored: each frame brings its own).
ReflectionShotReport separate_reflection_shot(int frames, const std::function<ReflectionShotFrame(int)>& frame,
                                              const ReflectionSource& codes, const ReflectionSettings& settings,
                                              std::uint32_t seed,
                                              const std::function<void(int, ReflectionLayers&&)>& out);

// ---- A drawn window (1.5, 5 Dec 2026) --------------------------------------------------------------------------
// The app's region for Reflection: automatic detection missed its gate (configs/experiments/
// step24_reflection_detector_1_5.json), so the user draws where the glass is. An ellipse or a rectangle, rotated, in
// frame fractions (cx, w across the width; cy, h down the height), with a soft edge `feather` (a share of the frame
// height) that fades from 1 inside to 0 at feather beyond the edge. The same window at any frame size gives the same
// region, so the viewer's preview and the export agree.
//
// 10 Dec 2026 (Ahmed: "a free mask we can draw as we want, animate, autokey like Nuke, and soften its edges"): a third
// shape, free: a closed outline through `points`, a smooth curve (closed Catmull-Rom) or straight edges. The points sit
// in the window's own frame (x across, y down, -0.5..0.5 of w and h before the rotation), so X, Y, W, H and Angle move,
// size and turn a free shape as they do the others, and each key can hold its own points (they move point by point).
// The edge: feather > 0 fades outward (as before), feather < 0 inward (0 at the outline, 1 at |feather| inside), as
// Nuke's feather does.
struct ReflectionWindow {
    bool ellipse = true;
    float cx = 0.5f, cy = 0.5f;     // centre, 0..1 of width / height
    float w = 0.4f, h = 0.4f;       // size, 0..1 of width / height
    float angle_deg = 0.0f;         // clockwise
    float feather = 0.03f;          // soft edge, a share of the frame height (0: hard; < 0: inward)
    bool free = false;              // a free shape: `points` (then `ellipse` is not used)
    bool smooth = true;             // free: a smooth curve through the points; false: straight edges
    std::vector<std::array<float, 2>> points;   // free: 3 or more, in the window's own frame (see above)
    bool operator==(const ReflectionWindow&) const = default;
};

// Empty when valid: finite values, size in (0, 2], centre in [-0.5, 1.5], feather in [-0.5, 0.5]; a free shape has 3
// or more finite points within [-2, 2].
std::string reflection_window_error(const ReflectionWindow& win);

// The outline in frame pixels (x right, y down) for a frame `width` x `height`: the ellipse, the rectangle or the free
// shape's curve, as a closed polygon (the last point is not repeated). What the weights fill, and what the app draws.
std::vector<std::array<double, 2>> reflection_window_outline(const ReflectionWindow& win, int width, int height);

// A free shape's point `i` in frame pixels, and the inverse: point `i` put at frame pixel (x, y). Out of range: nothing.
std::array<double, 2> reflection_point_px(const ReflectionWindow& win, std::size_t i, int width, int height);
void reflection_set_point_px(ReflectionWindow& win, std::size_t i, double x, double y, int width, int height);

// A free window from an outline drawn in frame pixels (3 or more points): centred on its bounding box, upright, the
// points in its own frame. Feather and smooth are kept from `like`. Fewer than 3 points: `like` unchanged.
ReflectionWindow reflection_free_window(const std::vector<std::array<double, 2>>& px, int width, int height,
                                        const ReflectionWindow& like);

// A free shape's points from an ellipse or rectangle of the same window (8 round an ellipse, 4 corners of a rectangle),
// so switching to Free starts from the shape that was there.
std::vector<std::array<float, 2>> reflection_points_like(const ReflectionWindow& win);

// Fewer points along a drawn line (Douglas-Peucker, `tolerance` in the line's units), closed: the first point kept.
std::vector<std::array<double, 2>> reflection_simplify(const std::vector<std::array<double, 2>>& line, double tolerance);

// The window's weights (0..1), width x height, row major.
std::vector<float> reflection_window_weights(const ReflectionWindow& win, int width, int height);

// ---- Keys (1.5, 10 Dec 2026, Ahmed: "keyframe for reflection draw and reflection parameter") --------------------------
// On a moving shot the glass leaves a window drawn once. A key holds the window and Reflection at a frame of the shot
// (the shot's own frame number, as the grain's seed counts them); between two keys each value moves in a straight line,
// before the first and after the last the nearest key holds. The window's shape is the shot's, not a key's. No keys:
// the one window and Reflection for the whole shot, as before. A free shape's points move point by point between two
// keys with as many points; otherwise (a key without points, or a different count) the earlier key's points hold.
struct ReflectionKey {
    int frame = 0;
    ReflectionWindow window;
    double amount = 1.0;
    bool operator==(const ReflectionKey&) const = default;
};
// Sorted by frame, one key a frame (a later one replaces an earlier one at the same frame).
void sort_reflection_keys(std::vector<ReflectionKey>& keys);
// The window (with `shape`'s ellipse) and Reflection at `frame`; keys sorted. With no keys: `fallback` and `amount`.
ReflectionWindow reflection_window_at(const std::vector<ReflectionKey>& keys, int frame, const ReflectionWindow& fallback);
double reflection_amount_at(const std::vector<ReflectionKey>& keys, int frame, double fallback) noexcept;

}  // namespace rudra
