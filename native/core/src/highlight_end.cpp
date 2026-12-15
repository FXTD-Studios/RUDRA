#include "rudra/core/highlight_end.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <set>

#include "rudra/core/video_predict.hpp"   // area_resize

namespace rudra {

HighlightEnd highlight_end_frame(const PlanarBuffer& in) {
    HighlightEnd e;
    if (in.empty() || in.channels() < 3) return e;
    PlanarBuffer small;
    const PlanarBuffer* src = &in;
    if (in.width() > kHighlightEndWidth) {
        // The gate's tool: max(1, round(h * 960 / w)), Python's round (half to even, the default rounding mode here).
        const int h = std::max(1, int(std::nearbyint(double(in.height()) * double(kHighlightEndWidth) / double(in.width()))));
        small = area_resize(in, h, kHighlightEndWidth);
        src = &small;
    }
    const int w = src->width(), h = src->height();
    const std::size_t n = std::size_t(w) * std::size_t(h);
    const float *r = src->plane(0), *g = src->plane(1), *b = src->plane(2);
    std::vector<float> m(n);
    std::vector<std::uint8_t> code(n);
    std::array<std::uint64_t, 256> hist{};
    for (std::size_t i = 0; i < n; ++i) {
        m[i] = std::max(r[i], std::max(g[i], b[i]));
        // numpy: np.rint(m * 255.0) on float32 (the product stays float32), half to even.
        const float c = std::nearbyint(m[i] * 255.0f);
        code[i] = std::uint8_t(std::clamp(c, 0.0f, 255.0f));
        ++hist[code[i]];
    }
    const double N = double(n);
    std::uint64_t ge230 = 0, near = 0;
    for (int k = 230; k < 256; ++k) ge230 += hist[std::size_t(k)];
    for (int k = 245; k < 255; ++k) near += hist[std::size_t(k)];
    e.top230 = std::log10(double(ge230) / N + 1e-5);
    e.pile255 = std::log2((double(hist[255]) / N + 1e-5) / (double(near) / N / 10.0 + 1e-5));
    // The gradient: the right neighbour's step plus the lower neighbour's (0 past the last column and row).
    std::uint64_t at255 = 0, flat = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
            if (code[i] != 255) continue;
            ++at255;
            const float gx = x + 1 < w ? std::fabs(m[i + 1] - m[i]) : 0.0f;
            const float gy = y + 1 < h ? std::fabs(m[i + std::size_t(w)] - m[i]) : 0.0f;
            if (gx + gy == 0.0f) ++flat;
        }
    e.flat255 = at255 ? double(flat) / double(at255) : 0.0;
    e.frames = 1;
    return e;
}

HighlightEnd highlight_end_mean(std::span<const HighlightEnd> frames) {
    HighlightEnd e;
    if (frames.empty()) return e;
    for (const HighlightEnd& f : frames) {
        e.top230 += f.top230;
        e.pile255 += f.pile255;
        e.flat255 += f.flat255;
    }
    const double k = double(frames.size());
    e.top230 /= k;
    e.pile255 /= k;
    e.flat255 /= k;
    e.frames = int(frames.size());
    return e;
}

std::vector<int> highlight_end_picks(int n) {
    std::vector<int> out;
    if (n <= 0) return out;
    if (n <= kHighlightEndFrames) {
        for (int i = 0; i < n; ++i) out.push_back(i);
        return out;
    }
    std::set<int> picks;
    for (int i = 0; i < kHighlightEndFrames; ++i)
        picks.insert(int(std::lround(double(i) * double(n - 1) / double(kHighlightEndFrames - 1))));
    return {picks.begin(), picks.end()};
}

PictureSource source_from_highlights(const HighlightEnd& f) {
    PictureSource s;
    s.soft = f.top230 > kSoftTop230Above && f.pile255 < kSoftPile255Below && f.flat255 < kSoftFlat255Below;
    if (s.soft) {
        s.curve = SourceCurve::Reinhard;
        s.reason = "the highlights reach near white and roll off softly (few pixels at 255, no flat clipped areas)";
    } else if (f.top230 <= kSoftTop230Above) {
        s.reason = "the shot does not reach near white";
    } else if (f.pile255 >= kSoftPile255Below) {
        s.reason = "the highlights pile up at 255 (a hard clip)";
    } else {
        s.reason = "flat clipped areas at 255";
    }
    return s;
}

}  // namespace rudra
