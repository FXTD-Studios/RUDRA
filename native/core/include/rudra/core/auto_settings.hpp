#pragma once
// 1.5 Step 7 (29 Nov 2026): the Auto button, first version. One decision from what RUDRA already
// knows about the shot, with the reason in one line:
//   curve   Step 5's suggestion from the tags (suggest_source_curve: BT.1886 shoulder for video), except
//           that a curve set to ACES is kept (no tag says an SDR came out of ACES 2.0; the colorist does);
//           1.5 row 72 (9 Dec 2026): where the tags can only say video, how the shot's highlights end
//           (core/highlight_end.hpp) chooses between the shoulder and Reinhard;
//   route   learned ACES 2.0 only for an ACES 2.0 SDR with the model loaded, else analytic (the route
//           the learned model's own warning sends every other grade to);
//   AI fill only where the clip fill alone is not enough: one area of the fill's own mask (max(R, G, B)
//           code >= 250, rudra/genfill/masks.py tau_high) of at least kAutoAiLargestPct of the frame (an
//           open door, a window, a sky), and only when AI generation is on and the fill is set up;
//   output  a grading master: ACES 2065-1 EXR (the learned route writes it half, ST 2065-4; the analytic
//           one float), every frame of a movie or a sequence, the frame of a still.
// The final Auto (Step 12) uses the learned shoulder (Step 9) and route (Step 10).

#include <cstdint>
#include <optional>
#include <string>

#include "rudra/core/highlight_end.hpp"
#include "rudra/core/source_curve.hpp"

namespace rudra {

// The clipped areas of an 8-bit SDR frame as the AI fill's mask sees them (max(R, G, B) >= `code`,
// its tau_high), 4-connected.
struct ClipShape {
    double full_pct = 0.0;      // of the frame (every pixel at or above the code)
    double largest_pct = 0.0;   // the largest single area, of the frame
    int areas = 0;              // areas of at least kClipShapeMinPx pixels
};
inline constexpr int kClipShapeMinPx = 16;
// rgb8: h x w x 3 interleaved.
ClipShape clip_shape(const std::uint8_t* rgb8, int width, int height, int code = 250);

// Measured 29 Nov 2026 on three frames each (10 / 50 / 90 %, at 960 wide): largest area 7.5 to 7.8 %
// on 09V (the door: on), 9 % on 07V and testwindow, 1 to 2 % on 04V and 02, 0.2 to 0.46 % on 03V,
// 0.04 to 0.06 % on 01V and 0.01 to 0.02 % on 04 (speculars: off; 04's fill was the one that
// flickered). A first threshold, to be checked against Step 12's gates.
inline constexpr double kAutoAiLargestPct = 0.25;

struct AutoInput {
    bool movie = false, sequence = false;              // a video file / a folder of frames (else a still)
    std::string transfer, still_tag, still_profile;    // the tags (suggest_source_curve's inputs)
    std::optional<SourceCurve> current;                // the curve set now
    ClipShape clip;                                    // of the frame on screen
    bool clip_measured = false;
    bool learned_ready = false;                        // the learned ACES 2.0 model is loaded
    bool ai_available = false;                         // AI generation on and the fill set up
    std::optional<HighlightEnd> highlights;            // 1.5 row 72: how the shot's highlights end, once read
    bool picture_rule = true;                          // false for EXR frames: linear, no SDR curve to read
    std::optional<int> cicp_transfer;                  // a still's H.273 transfer code
};

struct AutoChoice {
    SourceCurve curve = kSuggestedVideoCurve;
    bool hdr_source = false;                           // PQ / HLG: not an SDR source, nothing changed
    std::string route = "analytic";                    // "analytic" or "aces"
    bool ai_fill = false;
    bool from_picture = false;                         // 1.5 row 72: Reinhard, chosen by the shot's highlights
    std::string output = "sequence";                   // "still" or "sequence"
    std::string image = "exr32";                       // "exr32" (analytic) or "exr16" (learned)
    std::string preset;                                // in words
    std::string reason;                                // the one line
};

AutoChoice auto_choose(const AutoInput& in);

}  // namespace rudra
