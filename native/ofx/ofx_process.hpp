#pragma once
// The OFX plug-in's picture (roadmap 5.1, 20 Oct 2026): one SDR frame from the
// host to scene-linear or PQ HDR through RUDRA's own master chain, the
// analytic reconstruction (no model: no GPU, no package, nothing to install
// beside the plug-in). The same grade_master the app's Master EXR and movie
// exports run, so a frame from Resolve or Nuke is the frame RUDRA masters.
//
// No OFX here: the plug-in (ofx/plugin.cpp) hands this the host's pixels, and
// the tests call it directly.
//
// In: RGBA float, the SDR as display code in [0, 1] (the host's Rec.709
// timeline, Gamma 2.4 / BT.1886 or sRGB), Rec.709 primaries; values outside
// [0, 1] are clamped. Out: RGBA float in one of
//   linear_rec2020   scene-linear Rec.2020, 1.0 = diffuse white (203 nits)
//   linear_acescg    scene-linear ACEScg (AP1), 1.0 = diffuse white
//   pq_rec2020       ST 2084 code in [0, 1], Rec.2020 (an HDR10 timeline)
// Alpha: the source's (default), or, for a matte in the host, the luminance limit, what AI drew, the reflection (its share
// of the pixel) or what the reflection's fill drew (4 Dec 2026).
//
// Two routes (25 Nov 2026, phase 2): "analytic", in this process on the CPU, and "learned",
// RUDRA's learned ACES 2.0 engine run beside the host (engine_client.hpp). The learned route
// uses Exposure, Strength (the engine's trim), the luminance limit and Output; Source curve, Recovery,
// Fill clipped highlights and Anchor are the analytic route's.
//
// 26 Nov 2026 (phase 3): the luminance limit (the app's Reconstruct > Region, core/composite.hpp
// ReconstructionRegion) on both routes and for AI fill, and AI fill itself (fill_store.hpp). Exposure is
// applied after the master (grade_master scales by 2^EV only, below its ceiling), so a stored fill, made at
// 0 EV, takes it too.
//
// Rows: the first row given is the picture's top (the plug-in hands the host's rows top first, with a
// negative stride for OFX's bottom-up images), so the learned model and AI fill see the picture upright.

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

// What the plug-in itself passes (ofx/plugin.cpp keeps to this plain interface): no RUDRA types.
namespace rudra_ofx {

struct Settings {
    std::string route = "analytic";        // analytic, learned
    std::string source_curve = "bt1886";   // core/source_curve.hpp ids
    double exposure_ev = 0.0;              // -3 .. +3
    double strength = 1.0;                 // the reconstruction's, 0 .. 1
    std::string recovery_mode = "all";     // all, highlights, shadows, off
    bool clip_fill = true;
    bool anchor = true;
    std::string output = "linear_rec2020";
    // The luminance limit, by the SDR's Rec.709 luma (0 .. 1): off, highlights (above highlights_from),
    // shadows (below shadows_below), both, band (band_from .. band_to); each edge `limit_softness` wide.
    std::string limit = "off";
    double highlights_from = 0.75, shadows_below = 0.15, band_from = 0.50, band_to = 0.90, limit_softness = 0.10;
    std::string alpha = "source";          // source, limit, ai_fill, reflection, reflection_fill
    // AI fill (phase 3).
    bool ai_fill = false;
    bool prefetch_prompt = true;
    std::string shot_id;                   // the instance's own (a hidden parameter, made at the first Generate)
    std::string clip_key;                  // 23 Dec 2026 (After Effects, Premiere Pro): which piece of the clip, for the stored
                                           // fill's key, where frame 1 is the clip's own first frame ("" for OFX hosts)
    std::string prompt;
    int seed = 0;
    int steps = 30;                        // the fill's steps (27 Nov 2026): fewer is faster, below 20 can draw stripes
    double prompt_strength = 1.0;          // 1.3.2: how strongly the prompt steers the fill, 0 .. 2 (the app's Deliver's)
    int frame = 0, first_frame = 0, last_frame = 0;   // this frame and the clip's
    int to_frame = 0;                      // 1.3.2: AI fill's To as set (0: the clip's end); Generate refuses one before the first
    int flat_top = 0;                      // 1.3.2: flat_top_below_white of the picture coming in (the last full-size one)
    std::string colour_style;              // 1.3.2: the OpenFX colour management style the host chose ("" without it)
    std::string input_colourspace;         // 1.3.2: with it, the colourspace the host says the source arrives in
    bool full_size = true;                 // render scale 1: only then is a frame stored or a stored fill shown
    std::string host_label;                // 1.3.2: "Resolve", "Nuke" or "" (23 Dec 2026: "After Effects", "Premiere Pro"):
                                           // the guide in the picture names it
    // The Mask input (27 Nov 2026): width x height weights, the top row first, 0 .. 1; empty = none. Where it is 0
    // the picture is RUDRA's plain inverse (no reconstruction, no AI fill), where it is 1 RUDRA's in full.
    // With mask_use "reflection" it marks the reflection instead, and the reconstruction acts on the whole frame.
    std::vector<float> mask;
    // Reflection (4 Dec 2026, core/reflection.hpp, research/reflection_sep): inside the region the Mask marks, the master
    // is split into Base (what is under the glass) + Specular (the reflection). Nothing happens without a Mask marking
    // the reflection: a smooth bright layer is also fog, fire and sky, so RUDRA does not look for one itself.
    std::string mask_use = "reconstruction";   // reconstruction (the Mask limits RUDRA, as before), reflection
    double reflection = 1.0;                   // the reflection's strength: 1 = the master unchanged, 0 = removed
    bool glass = false;                        // the reflection follows Exposure like glass (falls faster below 0 EV)
    double glass_falloff = 2.0;                // stops of reflection per stop of exposure taken away, beyond Exposure's own
    std::string reflection_view = "picture";   // picture, base (under the glass), specular (the reflection alone)
    int source_bits = 8;                       // the source's bit depth: how much detail its codes can still hold
};

// What a render did: `error` empty on success; `note` AI fill's state in one line ("" when off); `log` a line for the
// plug-in's log only (1.3.2: each frame AI fill stored, so a session's log shows how far collecting got); `guide` the
// words drawn in the picture until the fill is shown (1.3.2; "" when none).
struct Outcome {
    std::string error;
    std::string note;
    std::string log;
    std::string guide;
};

// Resolve's AI fill frames (1.3.2). Resolve hands a plug-in its clip's frames by their source media numbers and does
// not say where a trimmed clip starts (its frame range can be the whole media, or a placeholder), so Generate there
// takes From, else the playhead, to To, else the clip's end as Resolve's timeline suite gives it (`timeline_end`),
// else the clip's frame range end (`clip_end`) when either is at most kMaxFillFrames away, else 100 frames.
inline constexpr int kMaxFillFrames = 2000;   // ofx_fill::kMaxFrames
struct FrameSpan {
    int first = 0, last = 0;
};
FrameSpan resolve_frames(int playhead, int from, int to, double timeline_end, double clip_end);

// The code (of 255) where the picture's highlights stop flat when that is under AI fill's clipped code (240), else 0
// (1.3.2, 27 Nov 2026). Clipped highlights are a flat top; one under 240 means the clip is clipped but arrives
// re-encoded: a colour-managed Resolve project handed RUDRA's node an HDR picture whose clipped sky stopped at 195, and
// RUDRA, which reads SDR Rec.709 codes, found nothing to recover. Flat: at least 0.5 % of the pixels (every other one in
// each direction is looked at) within 2 codes of the brightest. RGBA rows, `row` floats apart.
int flat_top_below_white(const float* rgba, std::ptrdiff_t row, int width, int height);
// What the node says about such a picture, in the host's terms ("Resolve", "Nuke", else general); `managed`: the host
// manages colour for RUDRA (OpenFX colour management) and handed it this all the same.
std::string flat_top_advice(int code, const std::string& host_label, bool managed = false);

// OpenFX colour management (1.3.2, 27 Nov 2026). A host that manages colour (Resolve's "Enable OpenFX Color Management")
// is asked for RUDRA's source as the SDR's Rec.709 display codes, and told what its output is by Output; in the style
// the host chose: the native config's names from Core up, the generic ones in Basic, nothing without colour management
// (then the host hands its working space: a colour-managed Resolve project handed an HDR picture).
std::vector<std::string> colour_source_preferences(const std::string& style);
// `input`: the colourspace the host says the source arrives in. "Raw" (25 Dec 2026) is a host that offers OpenFX colour
// management but does not manage this project (Resolve's DaVinci YRGB): the output is named Raw too, as the picture stays in
// the timeline's own terms.
std::string colour_output(const std::string& output, const std::string& style, const std::string& input = {});
// Why the picture coming in is not what RUDRA reads, "" when it is: under colour management a colourspace that is not
// SDR display, or highlights that stop flat under white (flat_top_below_white).
std::string input_problem(const Settings& s);
// 1.5 (Step 7, OpenFX colour management): the SDR display colourspaces RUDRA takes besides Rec.709 BT.1886, and
// turns into the BT.1886 codes it reads. A host may hand the second choice of the preferences (Core and up:
// "srgb_display") when it cannot make the first; those codes are sRGB-encoded display light, which RUDRA re-encodes
// with BT.1886's 2.4 (black 0) before anything else, so every Source curve reads what it expects and white stays at 1.
// "" when the input needs nothing (or is not one RUDRA converts).
std::string input_conversion(const Settings& s);
// sRGB display codes to BT.1886 (gamma 2.4) display codes, RGB of RGBA rows `row` floats apart; alpha kept. A copy
// with rows 4 * width floats apart.
std::vector<float> srgb_display_to_bt1886(const float* rgba, std::ptrdiff_t row, int width, int height);

std::vector<std::string> source_ids();      // the Source menu, in the plug-in's append-only order (a host stores the index)
std::vector<std::string> source_labels();
int default_source();                       // BT.1886's index

// The picture (above). `src`/`dst`: the first pixel of the top row; `*_row_floats`: floats from one row
// to the next down (negative for OFX's bottom-up rows).
Outcome render(const Settings& s, const float* src, std::ptrdiff_t src_row_floats, float* dst, std::ptrdiff_t dst_row_floats,
               int width, int height);
// Phase 1's call, every newer setting at its default; "" on success, else why not.
std::string render(const std::string& route, const std::string& source_curve, double exposure_ev, double strength,
                   const std::string& recovery_mode, bool clip_fill, bool anchor, const std::string& output, const float* src,
                   std::ptrdiff_t src_row_floats, float* dst, std::ptrdiff_t dst_row_floats, int width, int height);

// AI fill's buttons, from the host's main thread: "" on success, else why not.
std::string ai_generate(const Settings& s);
std::string ai_cancel(const Settings& s);
std::string ai_clear(const Settings& s);
std::string ai_status(const Settings& s);   // one line for the Status parameter
std::string new_shot_id();                  // 16 hex digits, for the hidden parameter
// How far AI fill is, for a progress bar and for a host's frame cache (23 Dec 2026, adobe/): `state` none, collecting,
// running, done, failed or cancelled ("off" with AI fill off); `fraction` 0 .. 1 of that state's work; `text` ai_status's
// line; `detail` the job's last word.
struct AiProgress {
    std::string state = "off";
    double fraction = 0.0;
    std::string text, detail;
};
AiProgress ai_progress(const Settings& s);

// Suggest prompt (1.3.2): a prompt for AI fill from one frame, as the RUDRA app's Suggest a prompt makes it (what the
// clipped areas point to and, when RUDRA's AI fill setup installed Florence-2, "From this shot" first).
struct PromptSuggestion {
    bool ready = false;                 // false and no error: still being made (ask again with ai_suggestion)
    std::string error;                  // why there is none
    std::string text, label, reason;    // the first suggestion, what Prompt takes
    std::vector<std::string> others;    // the other suggestions' labels
    std::string note;                   // why there is no "From this shot", when there is none
};
// From the host's main thread: starts a suggestion for this frame (8-bit RGB, the top row first) and waits up to
// `wait_seconds` for it, calling `tick` (the share of the wait gone) meanwhile; tick returning false stops the wait.
PromptSuggestion ai_suggest(const Settings& s, const unsigned char* rgb, int width, int height, double wait_seconds,
                            const std::function<bool(double)>& tick = {});
// The suggestion started last for this shot, read again (ready once made).
PromptSuggestion ai_suggestion(const Settings& s);

// Ends the learned engine, if one runs (the plug-in's unload). A running AI fill ends with the host.
void stop_engine();

}  // namespace rudra_ofx

#ifndef RUDRA_OFX_PLAIN
#include "rudra/core/composite.hpp"
#include "rudra/platform/result.hpp"

namespace rudra {

struct OfxGrade {
    std::string route = "analytic";        // analytic, learned
    std::string source_curve = "bt1886";   // core/source_curve.hpp ids
    double exposure_ev = 0.0;              // -3 .. +3
    double strength = 1.0;                 // the reconstruction's, 0 .. 1
    std::string recovery_mode = "all";     // all, highlights, shadows, off
    bool clip_fill = true;
    bool anchor = true;
    std::string output = "linear_rec2020";
    ReconstructionRegion region;           // the luminance limit (off: the whole frame)
    std::string alpha = "source";          // source, limit, ai_fill (no fill here: 0), reflection, reflection_fill
};

// The output choices, in the plug-in's menu order.
inline constexpr const char* kOfxOutputs[] = {"linear_rec2020", "linear_acescg", "pq_rec2020"};

// The luminance limit of the plain settings (off: disabled).
ReconstructionRegion ofx_region(const rudra_ofx::Settings& s);
OfxGrade ofx_grade(const rudra_ofx::Settings& s);

// `src`/`dst`: the first pixel of the top row; `*_row_floats`: floats from one row to the next down.
// The whole frame: the anchor and the grain settling look at neighbours.
Result<void> render_sdr_to_hdr(const OfxGrade& grade, const float* src, std::ptrdiff_t src_row_floats, float* dst,
                               std::ptrdiff_t dst_row_floats, int width, int height);

}  // namespace rudra
#endif  // RUDRA_OFX_PLAIN
