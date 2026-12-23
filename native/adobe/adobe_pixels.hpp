#pragma once
// RUDRA for After Effects and Premiere Pro (1.5, 20 Dec 2026): what the Adobe plug-in (adobe/plugin.cpp, the After
// Effects SDK) does that needs no SDK, so it is built and tested everywhere.
//
// One effect serves both hosts: Premiere Pro runs After Effects API effects. The picture is the OFX plug-in's
// (ofx/ofx_process.hpp, rudra_ofx::render): the same master chain as the app's exports, on RGBA float rows, the top row
// first. The hosts hand other layouts:
//   After Effects   ARGB, 8-bit (0..255), 16-bit (0..32768, PF_MAX_CHAN16) or 32-bit float, rows top first
//   Premiere Pro    BGRA, 8-bit or 32-bit float (PrPixelFormat_BGRA_4444_8u / _32f, which the effect asks for)
// so this turns any of them into RGBA float and back. 8 and 16 bits cannot hold HDR: linear output above 1.0 is cut
// there, which the effect's Output menu says (PQ fits, it is a code in 0..1).

#include <cstddef>
#include <string>
#include <vector>

#define RUDRA_OFX_PLAIN
#include "ofx_process.hpp"

namespace rudra_adobe {

enum class Layout { argb8, argb16, argb32f, bgra8, bgra32f };

// A host image: `data` the first pixel of the top row, `row_bytes` from one row to the next down.
struct Image {
    Layout layout = Layout::argb32f;
    void* data = nullptr;
    std::ptrdiff_t row_bytes = 0;
    int width = 0, height = 0;
};

std::size_t bytes_per_pixel(Layout l);
// The host's pixels as RGBA float, rows 4 * width apart, the top row first. 8 and 16 bits become 0..1.
std::vector<float> to_rgba(const Image& in);
// RGBA float rows (4 * width apart) into the host's image; 8 and 16 bits are clamped to 0..1 and rounded.
void from_rgba(const float* rgba, const Image& out);

// The effect's parameters as the host stores them (menus 1-based, as After Effects popups are) and what they mean.
struct Params {
    int source = 0;          // 1-based index into rudra_ofx::source_ids(); 0: BT.1886 (the default)
    double exposure_ev = 0.0;
    double strength = 1.0;
    int recovery = 1;        // all, highlights, shadows, off
    bool clip_fill = true;
    bool anchor = true;
    int output = 1;          // linear Rec.2020, linear ACEScg, PQ Rec.2020
    int route = 1;           // analytic, learned
    int limit = 1;           // off, highlights, shadows, both, band
    double highlights_from = 0.75, shadows_below = 0.15, softness = 0.10;
    // AI fill (23 Dec 2026, adobe_fill.hpp).
    bool ai_fill = false;
    double prompt_strength = 1.0;
    int from = 0, to = 0;    // 1 = the clip's first frame; 0: its first and its last
    int steps = 30, seed = 0;
    int alpha = 1;           // source alpha, what AI drew
};
// "A|B|C", the After Effects popup string of each menu.
std::string source_menu();
std::string recovery_menu();
std::string output_menu();
std::string route_menu();
std::string limit_menu();
std::string alpha_menu();
rudra_ofx::Settings settings(const Params& p, const std::string& host_label);

// The whole effect on one image: host pixels in, host pixels out (they may be the same image). An 8- or 16-bit output
// cannot hold values above 1, so a linear Output there is refused with a message rather than clipped.
rudra_ofx::Outcome render(const Params& p, const std::string& host_label, const Image& in, const Image& out);
// The same with settings made elsewhere (adobe_fill.cpp); `codes` takes the RGBA float picture that came in.
rudra_ofx::Outcome render(const rudra_ofx::Settings& s, const Image& in, const Image& out, std::vector<float>* codes = nullptr);

}  // namespace rudra_adobe
