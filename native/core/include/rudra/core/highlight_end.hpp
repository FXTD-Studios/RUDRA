#pragma once
// 1.5 checklist row 72 (9 Dec 2026): Auto's Source per shot from the SDR alone, the BT.1886 shoulder or Reinhard, by
// how the shot's highlights end. Registered in configs/experiments/row72_auto_source_softroll_1_5.json before any
// held-out frame was read; its gate passed on 9 Dec (reports/row72/gate.md). On real SDR (Netflix's Dolby Vision trim
// pass and the Meridian encode) every shot it sent to Reinhard came closer to the HDR master, by 4.5 to 8.4 dB
// PU21-PSNR, and it leaves a shot on the shoulder whenever the picture cannot tell: one that does not reach near
// white, one whose highlights pile up at 255 (a hard clip), one with flat clipped areas. The three measures are
// tools/step16_source_curve.frame_features' own; tools/row72_auto_source.py is the reference.

#include <span>
#include <string>
#include <vector>

#include "rudra/core/image.hpp"
#include "rudra/core/source_curve.hpp"

namespace rudra {

// The width the measures are taken at (the gate's), and the frames read from a shot: up to 12, spread over it.
inline constexpr int kHighlightEndWidth = 960;
inline constexpr int kHighlightEndFrames = 12;
// The frozen rule (row 72's registration): Reinhard when all three hold.
inline constexpr double kSoftTop230Above = -2.5;    // the shot reaches near white
inline constexpr double kSoftPile255Below = -2.0;   // code 255 holds under a quarter of the density just below it
inline constexpr double kSoftFlat255Below = 0.02;   // almost no flat areas at 255

// On max(R, G, B) in 8-bit codes (each pixel's code rounded half to even, as numpy's rint):
struct HighlightEnd {
    double top230 = 0.0;    // log10(share of the picture at code 230 or above + 1e-5)
    double pile255 = 0.0;   // log2((share at 255 + 1e-5) / (mean share over codes 245 to 254 + 1e-5))
    double flat255 = 0.0;   // share of the pixels at 255 whose gradient (right plus down neighbour) is 0; 0 with none
    int frames = 0;         // the frames measured (a shot's mean: how many)
};

// One frame: 3-channel planar codes in [0, 1], the video codes the app reads. A frame wider than 960 is
// area-resized to 960 wide first (area_resize, as the gate's tool read its frames); a narrower one is read as it is.
HighlightEnd highlight_end_frame(const PlanarBuffer& codes);
// The shot: each measure averaged over its frames (frames = their count; an empty span gives frames 0).
HighlightEnd highlight_end_mean(std::span<const HighlightEnd> frames);
// Up to kHighlightEndFrames indices spread evenly over n frames, the first and the last included (every frame when
// n is 12 or fewer), as tools/row72_auto_source.spread.
std::vector<int> highlight_end_picks(int n);

struct PictureSource {
    SourceCurve curve = SourceCurve::Bt1886Shoulder;
    bool soft = false;    // Reinhard: the highlights reach near white and roll off softly
    std::string reason;   // one sentence: what the highlights show
};
// The frozen rule on a shot's mean measures. Deterministic.
PictureSource source_from_highlights(const HighlightEnd& shot);

}  // namespace rudra
