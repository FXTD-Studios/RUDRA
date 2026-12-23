#include "rudra/core/shadow_patch.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace rudra {
namespace {

// Match the offline PQ16 table and nearest-linear-light rounding, including
// the first few positive codes where a float LUT can change the output.
const auto& table() {
    static const auto lut = [] {
        std::vector<double> t(65536);
        for (std::size_t i = 0; i < t.size(); ++i) {
            const double p = std::pow(double(i) / 65535., 32. / 2523.);
            const double v = std::max(p - 3424. / 4096., 0.) / (2413. / 128. - 2392. / 128. * p);
            t[i] = 10000. * std::pow(v, 16384. / 2610.);
        }
        return t;
    }();
    return lut;
}

int peak(const ShadowPixel& p) { return std::max({p[0], p[1], p[2]}); }

double light(const ShadowPixel& p) {
    const auto& t = table();
    return .2627 * t[p[0]] + .6780 * t[p[1]] + .0593 * t[p[2]];
}

ShadowPixel scale(const ShadowPixel& p, double gain) {
    const auto& t = table();
    ShadowPixel q{};
    for (std::size_t c = 0; c < p.size(); ++c) {
        const double target = t[p[c]] * gain;
        const auto idx = std::clamp<std::size_t>(std::size_t(std::lower_bound(t.begin(), t.end(), target) - t.begin()), 1, 65535);
        q[c] = std::uint16_t(target - t[idx-1] < t[idx] - target ? idx-1 : idx);
    }
    return peak(q) ? q : p;
}

bool faint(const ShadowFrameView& f, std::size_t i) {
    return f.limited_y[i] == 16 && peak(f.rgb16[i]) <= 771;
}

bool color_change(const ShadowPixel& a, const ShadowPixel& b) {
    const int green = int(a[1]) - b[1];
    return std::abs(int(a[0]) - b[0] - green) >= 17 || std::abs(int(a[2]) - b[2] - green) >= 17;
}

}  // namespace

double shadow_nits(std::uint16_t code) { return table()[code]; }

std::vector<ShadowPixel> ShadowPatchFilter::apply(std::span<const ShadowFrameView> window,
                                                  std::size_t current, int width, int height) {
    if (width <= 0 || height <= 0 || current >= window.size() || current > 2 || window.size()-current > 3)
        throw std::invalid_argument("Invalid shadow window");
    const auto count = std::size_t(width) * std::size_t(height);
    for (const auto& f : window)
        if (f.rgb16.size() != count || f.limited_y.size() != count || f.pq16.size() != count)
            throw std::invalid_argument("Shadow plane size mismatch");
    if (!current) {
        width_ = width;
        height_ = height;
        base_.assign(count, 0.);
        filtered_.assign(count, 0.);
        life_.assign(count, 0);
    } else if (width != width_ || height != height_) {
        throw std::invalid_argument("Missing first shadow frame");
    }
    const auto& f = window[current];
    const auto& prev = window[current ? current-1 : 0];
    std::vector<ShadowPixel> out(count);
    const double normal = std::exp2(.06), narrow = std::exp2(.03);
    for (int row = 0; row < height; ++row) {
        for (int col = 0; col < width; ++col) {
            const auto i = std::size_t(row)*width + col;
            const auto& p = f.pq16[i];
            if (!peak(p)) {
                life_[i] = 0;
                base_[i] = filtered_[i] = 0.;
                continue;
            }
            auto around = [&](auto visit) {
                for (int y = std::max(0,row-1); y <= std::min(height-1,row+1); ++y)
                    for (int x = std::max(0,col-1); x <= std::min(width-1,col+1); ++x)
                        visit(std::size_t(y)*width+x);
            };
            ShadowPixel capped = p;
            bool crossing = false;
            if (faint(f,i)) {
                double floor = std::numeric_limits<double>::infinity();
                for (const int dir : {-1,1}) {
                    for (int d = 1; d <= 2; ++d) {
                        const int k = int(current)+dir*d;
                        if (k < 0 || k >= int(window.size())) break;
                        const auto& other = window[std::size_t(k)];
                        if (!faint(other,i)) break;
                        if (peak(other.pq16[i])) continue;
                        bool changed = false;
                        double low = std::numeric_limits<double>::infinity();
                        around([&](std::size_t j) {
                            if (i == j) return;
                            changed |= color_change(other.rgb16[j],f.rgb16[j]);
                            for (int offset = 0; offset <= d; ++offset) {
                                const auto& sample = window[std::size_t(int(current)+dir*offset)];
                                if (!faint(sample,j) || !peak(sample.pq16[j])) return;
                            }
                            low = std::min(low,light(f.pq16[j]));
                        });
                        if (changed) floor = std::min(floor,low);
                    }
                }
                if (std::isfinite(floor))
                    capped = scale(p, std::clamp(floor/(128.*light(p)), 1./256., 1.));
                if (current && faint(prev,i))
                    around([&](std::size_t j) { crossing |= bool(peak(f.pq16[j])) != bool(peak(prev.pq16[j])); });
            }
            if (capped != p) life_[i] = 3;
            else if (life_[i] && current == 2) {
                bool settled = true;
                around([&](std::size_t j) {
                    settled &= f.rgb16[j] == prev.rgb16[j] && f.rgb16[j] == window[0].rgb16[j];
                });
                if (settled) life_[i] = 0;
            }
            bool stable = current && f.limited_y[i] == prev.limited_y[i] &&
                          peak(f.rgb16[i]) < 64*257 && peak(prev.rgb16[i]) < 64*257;
            for (std::size_t c = 0; stable && c < 3; ++c)
                stable = std::abs(int(f.rgb16[i][c])-prev.rgb16[i][c]) <= 771;
            auto limit = [&](const ShadowPixel& px, double prior) {
                if (!stable || prior <= 0.) return px;
                const double step = crossing ? narrow : normal;
                const double value = light(px);
                const double target = std::clamp(value, prior/step, prior*step);
                return target == value ? px : scale(px, target/value);
            };
            const auto base = limit(p,base_[i]);
            out[i] = life_[i] ? limit(capped,filtered_[i]) : base;
            base_[i] = light(base);
            filtered_[i] = life_[i] ? light(out[i]) : base_[i];
            if (life_[i]) --life_[i];
        }
    }
    return out;
}

}  // namespace rudra
