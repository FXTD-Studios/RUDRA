#include "rudra/core/qa_metrics.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <system_error>

#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

namespace rudra::qa {

std::optional<double> round6(double v) {
    if (!std::isfinite(v)) return std::nullopt;
    char buf[64];
    auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::general, 6);
    if (r.ec != std::errc{}) throw std::runtime_error("round6: to_chars failed");
    double out = 0.0;
    auto p = std::from_chars(buf, r.ptr, out);
    if (p.ec != std::errc{}) throw std::runtime_error("round6: from_chars failed");
    return out;
}

double StopHistogram::edge(int i) {
    if (i >= kBins) return 4.0;
    return static_cast<double>(i) * (4.0 / 4000.0);
}

void StopHistogram::add(std::span<const float> d) {
    if (d.empty()) return;
    const float cap = static_cast<float>(4.0 - 1e-6);
    float hi = d[0];
    for (float x : d) {
        if (x > hi || std::isnan(x)) hi = x;
        const double v = static_cast<double>(std::min(x, cap));
        if (!(v >= 0.0) || v > 4.0) continue;            // np.histogram drops values outside [0, 4]
        // searchsorted(BINS, v, side="right") - 1, the last edge inclusive; start from the arithmetic guess
        int i = static_cast<int>(v / 0.001);
        i = std::clamp(i, 0, kBins - 1);
        while (i > 0 && edge(i) > v) --i;
        while (i < kBins - 1 && edge(i + 1) <= v) ++i;
        ++hist_[static_cast<std::size_t>(i)];
    }
    max_ = std::max(max_, static_cast<double>(hi));
}

std::int64_t StopHistogram::n() const {
    std::int64_t s = 0;
    for (auto c : hist_) s += c;
    return s;
}

std::optional<double> StopHistogram::quantile(double q) const {
    const std::int64_t total = n();
    if (total == 0) return std::nullopt;
    const double target = q * static_cast<double>(total);
    std::int64_t cum = 0;
    int k = kBins;                                         // searchsorted past the end
    for (int i = 0; i < kBins; ++i) {
        cum += hist_[static_cast<std::size_t>(i)];
        if (static_cast<double>(cum) >= target) { k = i; break; }
    }
    return edge(std::min(k + 1, kBins));
}

void luminance_2020(std::span<const float> rgb, std::span<float> y) {
    if (rgb.size() != y.size() * 3) throw std::invalid_argument("luminance_2020: rgb must hold 3 values per pixel");
    const float wr = 0.2627f, wg = 0.6780f, wb = 0.0593f;
    for (std::size_t i = 0; i < y.size(); ++i) {
        const float a = rgb[3 * i] * wr;
        const float b = rgb[3 * i + 1] * wg;
        const float c = rgb[3 * i + 2] * wb;
        const float ab = a + b;
        y[i] = ab + c;
    }
}

}  // namespace rudra::qa
