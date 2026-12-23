#include "rudra/core/clean_skies.hpp"

#include <algorithm>
#include <cmath>

namespace rudra {

namespace {
// cv2.BORDER_REFLECT: fedcba|abcdefgh|hgfedcb (the edge pixel repeated), for any distance.
inline int mirror(int i, int n) noexcept {
    if (n == 1) return 0;
    const int period = 2 * n;
    i %= period;
    if (i < 0) i += period;
    return i < n ? i : period - 1 - i;
}

// The mean over a (2r + 1) run along one line (`n` samples `step` apart), mirrored at both ends.
void box_line(const double* in, double* out, int n, std::ptrdiff_t step, int r) {
    const int k = 2 * r + 1;
    double sum = 0.0;
    for (int j = -r; j <= r; ++j) sum += in[std::ptrdiff_t(mirror(j, n)) * step];
    for (int i = 0; i < n; ++i) {
        out[std::ptrdiff_t(i) * step] = sum / k;
        sum += in[std::ptrdiff_t(mirror(i + r + 1, n)) * step] - in[std::ptrdiff_t(mirror(i - r, n)) * step];
    }
}

inline std::uint32_t mix(std::uint32_t h, std::uint32_t k) noexcept {   // step15_clean._hash_u32, one key
    h ^= k;
    h *= 16777619u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return h;
}
}  // namespace

int clean_skies_radius(int width) noexcept {
    return std::max(2, int(std::lround(double(kCleanSkiesRadius1920) * width / 1920.0)));
}

void deband_sdr(PlanarBuffer& rgb01, double tau_codes, int radius) {
    if (!(tau_codes > 0.0) || rgb01.empty()) return;
    const int h = rgb01.height(), w = rgb01.width();
    const std::size_t n = rgb01.plane_size();
    const double tau = tau_codes / 255.0;
    std::vector<double> x(n), t(n), m(n);
    for (int c = 0; c < rgb01.channels(); ++c) {
        float* p = rgb01.plane(c);
        for (std::size_t i = 0; i < n; ++i) x[i] = double(p[i]);
        for (int y = 0; y < h; ++y) box_line(x.data() + std::size_t(y) * w, t.data() + std::size_t(y) * w, w, 1, radius);
        for (int col = 0; col < w; ++col) box_line(t.data() + col, m.data() + col, h, w, radius);
        for (std::size_t i = 0; i < n; ++i) {
            const double d = m[i] - x[i];
            const double a = std::clamp(1.0 - std::fabs(d) / tau, 0.0, 1.0);
            p[i] = float(std::clamp(x[i] + d * a * a, 0.0, 1.0));
        }
    }
}

void restore_line_texture(PlanarBuffer& clean, const PlanarBuffer& source) {
    const int w = source.width(), h = source.height();
    if (w < 5 || h < 5 || source.channels() != 3 || clean.channels() != 3 ||
        clean.width() != w || clean.height() != h) return;
    std::vector<float> luma(source.plane_size());
    for (std::size_t i = 0; i < luma.size(); ++i)
        luma[i] = 255.0f * (0.2126f * source.plane(0)[i] + 0.7152f * source.plane(1)[i] +
                            0.0722f * source.plane(2)[i]);

    // A monotone staircase has no local peaks or troughs. Require an extremum of
    // the same sign on five adjacent scanlines to reject isolated noise.
    const auto support = [&](std::ptrdiff_t i, std::ptrdiff_t across, std::ptrdiff_t along) {
        float strength = 1.0f;
        const float sign = luma[i] > luma[i - across] ? 1.0f : -1.0f;
        for (int offset : {0, -1, 1, -2, 2}) {
            const auto j = i + offset * along;
            const float a = sign * (luma[j] - luma[j - across]);
            const float b = sign * (luma[j] - luma[j + across]);
            strength = std::min(strength, std::min(a, b));
            if (strength <= 0.5f) return 0.0f;
        }
        return std::clamp((strength - 0.5f) * 2.0f, 0.0f, 1.0f);
    };
    for (int y = 2; y < h - 2; ++y) {
        for (int x = 2; x < w - 2; ++x) {
            const auto i = std::ptrdiff_t(y) * w + x;
            float keep = 0.0f;
            for (int d : {1, 2, 4, 8}) {
                if (x >= d && x + d < w) keep = std::max(keep, support(i, d, w));
                if (y >= d && y + d < h) keep = std::max(keep, support(i, d * std::ptrdiff_t(w), 1));
                if (keep >= 1.0f) break;
            }
            if (keep > 0.0f) {
                for (int c = 0; c < 3; ++c) {
                    float& v = clean.plane(c)[i];
                    v += keep * (source.plane(c)[i] - v);
                }
            }
        }
    }
}

void TemporalClean::apply(PlanarBuffer& rgb01) {
    if (!(s_ > 0.0) || rgb01.empty()) return;
    const std::size_t n = rgb01.span().size();
    if (prev_.size() != n || c_ != rgb01.channels() || h_ != rgb01.height() || w_ != rgb01.width()) {
        c_ = rgb01.channels(), h_ = rgb01.height(), w_ = rgb01.width();
        prev_.assign(rgb01.span().begin(), rgb01.span().end());
        return;
    }
    auto px = rgb01.span();
    for (std::size_t i = 0; i < n; ++i) {
        const double x = double(px[i]), p = prev_[i];
        const double d = std::fabs(x - p) * 255.0 / sigma_;
        const double y = std::clamp(p + (x - p) * (1.0 - s_ * std::exp(-d * d)), 0.0, 1.0);
        prev_[i] = y;
        px[i] = float(y);
    }
}

void clean_skies_sdr(PlanarBuffer& rgb01, TemporalClean* temporal) {
    deband_sdr(rgb01, kCleanSkiesTau, clean_skies_radius(rgb01.width()));
    if (temporal) temporal->apply(rgb01);
}

bool eight_bit_pixel_format(std::string_view pix_fmt) noexcept {
    if (pix_fmt.empty()) return false;
    for (std::string_view deep : {"p9", "p10", "p12", "p14", "p16", "p010", "p016", "p210", "p216", "p410", "p416", "rgb48",
                                  "rgba64", "bgr48", "bgra64", "x2rgb10", "x2bgr10", "y210", "y212", "v210", "nv20", "xv30",
                                  "xv36", "9le", "9be", "10le", "10be", "12le", "12be", "14le", "14be", "16le", "16be", "f16",
                                  "f32", "64le", "64be"})
        if (pix_fmt.find(deep) != std::string_view::npos) return false;
    return true;
}

double clean_skies_tpdf(std::uint32_t frame, std::uint32_t y, std::uint32_t x, std::uint32_t salt) noexcept {
    auto h = [&](std::uint32_t s) { return mix(mix(mix(mix(2166136261u, frame), s), y), x); };
    return double(h(salt)) / 4294967296.0 + double(h(salt + 7919u)) / 4294967296.0 - 1.0;
}

void dither_code_planes(PlanarBuffer& code01, std::uint32_t frame, double step) {
    if (!(step > 0.0) || code01.empty()) return;
    const int h = code01.height(), w = code01.width(), cs = std::min(3, code01.channels());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double d = clean_skies_tpdf(frame, std::uint32_t(y), std::uint32_t(x)) * step;
            const std::size_t i = std::size_t(y) * w + x;
            for (int c = 0; c < cs; ++c) code01.plane(c)[i] = float(std::clamp(double(code01.plane(c)[i]) + d, 0.0, 1.0));
        }
}

}  // namespace rudra
