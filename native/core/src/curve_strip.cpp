#include "rudra/core/curve_strip.hpp"

#include <algorithm>
#include <cmath>

#include "rudra/core/baseline.hpp"

namespace rudra {

SdrImage curve_strip_thumbnail(const SdrImage& sdr, int max_side) {
    const int h = sdr.height(), w = sdr.width();
    if (h <= 0 || w <= 0) return {};
    max_side = std::max(1, max_side);
    const int factor = std::max(1, int(std::ceil(double(std::max(h, w)) / double(max_side))));
    if (factor == 1) return sdr;
    const int th = std::max(1, h / factor), tw = std::max(1, w / factor);
    SdrImage out(th, tw);
    const PlanarBuffer& in = sdr.buffer();
    PlanarBuffer& o = out.buffer();
    const float n = float(factor * factor);
    for (int c = 0; c < 3; ++c)
        for (int y = 0; y < th; ++y)
            for (int x = 0; x < tw; ++x) {
                float sum = 0.0f;
                for (int dy = 0; dy < factor; ++dy)
                    for (int dx = 0; dx < factor; ++dx) sum += in.at(c, y * factor + dy, x * factor + dx);
                o.at(c, y, x) = sum / n;
            }
    return out;
}

std::vector<CurveStripTile> curve_strip(const SdrImage& small, const FrameScalars& scalars, float corpus_ev,
                                        const CompositeParams& params, std::span<const SourceCurve> curves, double ev) {
    std::vector<CurveStripTile> tiles;
    if (small.height() <= 0 || small.width() <= 0) return tiles;
    tiles.reserve(curves.size());
    for (const SourceCurve c : curves) {
        if (c == SourceCurve::Unknown) continue;
        CompositeParams cp = params;
        cp.source = c;
        cp.calibration.clear();   // fitted for one curve: each tile is the curve's own reading
        cp.reference = ReferenceFit{};
        const NetworkLinearImage base =
            corrected_baseline(small, corpus_ev, baseline_curve_params(scalars, cp, corpus_ev), shoulder_hue_keep_of(cp));
        tiles.push_back({c, exposure_bracket(base, ev)});
    }
    return tiles;
}

}  // namespace rudra
