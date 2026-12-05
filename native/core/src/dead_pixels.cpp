#include "rudra/core/dead_pixels.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <unordered_set>

namespace rudra {
namespace {

constexpr int kDx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
constexpr int kDy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};

// The median of 8 values (the mean of the middle two) and their range.
inline void median8(float v[8], float& med, float& range) {
    std::sort(v, v + 8);
    med = 0.5f * (v[3] + v[4]);
    range = v[7] - v[0];
}

}  // namespace

const char* dead_pixel_kind_name(DeadPixelKind k) noexcept {
    switch (k) {
        case DeadPixelKind::Hot: return "Hot pixel";
        case DeadPixelKind::Stuck: return "Stuck pixel";
        case DeadPixelKind::Dead: return "Dead pixel";
    }
    return "Pixel";
}

std::vector<std::uint8_t> dead_pixel_candidates(const PlanarBuffer& rgb, const DeadPixelOptions& o) {
    const int w = rgb.width(), h = rgb.height();
    std::vector<std::uint8_t> out(std::size_t(std::max(0, w)) * std::size_t(std::max(0, h)), 0);
    if (rgb.channels() < 3 || w < 3 || h < 3) return out;
    const float* p[3] = {rgb.plane(0), rgb.plane(1), rgb.plane(2)};
    const float quick = o.step * 0.5f;
    for (int y = 1; y < h - 1; ++y)
        for (int x = 1; x < w - 1; ++x) {
            const std::size_t i = std::size_t(y) * w + x;
            // Most pixels are near their four direct neighbours' mean: those are passed over at once.
            bool maybe = false;
            for (int c = 0; c < 3 && !maybe; ++c) {
                const float* q = p[c];
                const float m4 = 0.25f * (q[i - 1] + q[i + 1] + q[i - w] + q[i + w]);
                maybe = std::fabs(q[i] - m4) >= quick;
            }
            // Whether this frame can show a fault here at all: a black pixel in black, or a white one in white,
            // cannot be seen (nor told from its neighbours), so such a frame does not count against it.
            float lo = 1.f, hi = 0.f;
            for (int c = 0; c < 3; ++c) {
                const float* q = p[c];
                const float m4 = 0.25f * (q[i - 1] + q[i + 1] + q[i - w] + q[i + w]);
                lo = std::min(lo, m4), hi = std::max(hi, m4);
            }
            const bool testable = hi >= 0.10f && lo <= 0.85f;
            if (!testable) continue;
            out[i] = kDeadPixelTested;
            if (!maybe) continue;
            int up = 0, down = 0;
            for (int c = 0; c < 3; ++c) {
                float v[8];
                for (int k = 0; k < 8; ++k) v[k] = p[c][std::size_t(y + kDy[k]) * w + (x + kDx[k])];
                float med = 0, range = 0;
                median8(v, med, range);
                const float d = p[c][i] - med;
                // Down, a channel can fall no further than its neighbours are bright: a black photosite in a dark
                // area stands out by its neighbours' level, so it is enough that it falls most of the way to 0.
                const float need = d > 0 ? o.step : std::max(0.08f, std::min(o.step, 0.75f * med));
                if (std::fabs(d) < need || std::fabs(d) < o.spread * range) continue;
                (d > 0 ? up : down)++;
            }
            if (up == 0 && down == 0) continue;
            DeadPixelKind k = DeadPixelKind::Stuck;
            if (up == 3) k = DeadPixelKind::Hot;
            else if (down == 3) k = DeadPixelKind::Dead;
            out[i] = std::uint8_t(kDeadPixelTested + 1 + int(k));
        }
    return out;
}

bool DeadPixelFinder::add(const PlanarBuffer& rgb) {
    if (rgb.channels() < 3 || rgb.width() < 3 || rgb.height() < 3) return false;
    if (frames_ == 0) {
        w_ = rgb.width(), h_ = rgb.height();
        hits_.assign(std::size_t(w_) * h_, 0);
        tested_.assign(std::size_t(w_) * h_, 0);
        kind_hits_.assign(std::size_t(w_) * h_ * 3, 0);
        sum_.assign(std::size_t(w_) * h_ * 3, 0.f);
    } else if (rgb.width() != w_ || rgb.height() != h_) {
        return false;
    }
    const auto cand = dead_pixel_candidates(rgb, o_);
    for (std::size_t i = 0; i < cand.size(); ++i) {
        if (!cand[i]) continue;
        ++tested_[i];
        if (cand[i] == kDeadPixelTested) continue;
        ++hits_[i];
        ++kind_hits_[i * 3 + (cand[i] - kDeadPixelTested - 1)];
        for (int c = 0; c < 3; ++c) sum_[i * 3 + c] += rgb.plane(c)[i];
    }
    ++frames_;
    return true;
}

std::vector<DeadPixel> DeadPixelFinder::result() const {
    std::vector<DeadPixel> out;
    if (frames_ < std::max(1, o_.min_frames)) return out;
    for (std::size_t i = 0; i < hits_.size(); ++i) {
        // Of the frames that could show it, nearly all did (and enough frames could).
        if (hits_[i] < o_.min_frames || tested_[i] < o_.min_frames) continue;
        if (hits_[i] < int(std::ceil(o_.share * tested_[i] - 1e-9))) continue;
        DeadPixel d;
        d.x = int(i % std::size_t(w_)), d.y = int(i / std::size_t(w_));
        d.frames = hits_[i];
        int best = 0;
        for (int k = 1; k < 3; ++k)
            if (kind_hits_[i * 3 + k] > kind_hits_[i * 3 + best]) best = k;
        d.kind = DeadPixelKind(best);
        d.r = sum_[i * 3] / hits_[i], d.g = sum_[i * 3 + 1] / hits_[i], d.b = sum_[i * 3 + 2] / hits_[i];
        out.push_back(d);
        if (out.size() > o_.max_pixels) return {};   // a noisy or textured shot, not a sensor's broken photosites
    }
    return out;
}

int fix_dead_pixels(PlanarBuffer& rgb, std::span<const DeadPixel> pixels, int src_width, int src_height) {
    const int w = rgb.width(), h = rgb.height();
    if (pixels.empty() || rgb.channels() < 3 || w < 3 || h < 3) return 0;
    const double sx = src_width > 0 ? double(w) / src_width : 1.0;
    const double sy = src_height > 0 ? double(h) / src_height : 1.0;
    if (sx < 0.5 || sy < 0.5) return 0;   // smaller than half: a pixel is averaged away, nothing to take out
    std::vector<std::pair<int, int>> at;
    at.reserve(pixels.size());
    std::unordered_set<long long> bad;
    for (const auto& d : pixels) {
        const int x = std::clamp(int(std::floor((d.x + 0.5) * sx)), 0, w - 1);
        const int y = std::clamp(int(std::floor((d.y + 0.5) * sy)), 0, h - 1);
        at.emplace_back(x, y);
        bad.insert((long long)y * w + x);
    }
    int changed = 0;
    for (const auto& [x, y] : at) {
        for (int c = 0; c < 3; ++c) {
            float v[8];
            int n = 0;
            for (int k = 0; k < 8; ++k) {
                const int xx = x + kDx[k], yy = y + kDy[k];
                if (xx < 0 || yy < 0 || xx >= w || yy >= h || bad.count((long long)yy * w + xx)) continue;
                v[n++] = rgb.at(c, yy, xx);
            }
            if (n == 0) continue;
            std::sort(v, v + n);
            rgb.at(c, y, x) = n % 2 ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
        }
        ++changed;
    }
    return changed;
}

std::string dead_pixels_json(std::span<const DeadPixel> pixels) {
    nlohmann::json a = nlohmann::json::array();
    for (const auto& d : pixels)
        a.push_back({{"x", d.x}, {"y", d.y}, {"k", int(d.kind)}, {"r", d.r}, {"g", d.g}, {"b", d.b}, {"n", d.frames}});
    return a.dump();
}

std::vector<DeadPixel> dead_pixels_from_json(const std::string& text) {
    std::vector<DeadPixel> out;
    const auto a = nlohmann::json::parse(text, nullptr, false);
    if (!a.is_array()) return out;
    for (const auto& e : a) {
        if (!e.is_object() || !e.contains("x") || !e.contains("y")) continue;
        DeadPixel d;
        d.x = e.value("x", 0), d.y = e.value("y", 0);
        d.kind = DeadPixelKind(std::clamp(e.value("k", 0), 0, 2));
        d.r = e.value("r", 0.f), d.g = e.value("g", 0.f), d.b = e.value("b", 0.f);
        d.frames = e.value("n", 0);
        out.push_back(d);
    }
    return out;
}

}  // namespace rudra
