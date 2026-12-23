// Reflection (Specular / Veil) layer, region-first: see reflection.hpp. The C++ of
// research/reflection_sep (rs_sep.py, stage3a.py, stage3b.py's fill, glass.py) for one frame.
#include "rudra/core/reflection.hpp"

#include <algorithm>
#include <tuple>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

#include "parallel.hpp"
#include "rudra/core/baseline.hpp"

namespace rudra {
namespace {

constexpr float kLuma[3] = {0.2126f, 0.7152f, 0.0722f};
constexpr int kWorkRows = 540;               // the prototype's half-res grid of a 1080 frame
constexpr float kRefPeak = 3.3f;   // the 002 softbox's envelope peak: the prototype's absolute levels are relative to it

float smoothstep(float x, float a, float b) noexcept {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

struct Plane {
    int w = 0, h = 0;
    std::vector<float> v;
    Plane() = default;
    Plane(int w_, int h_, float fill = 0.0f) : w(w_), h(h_), v(std::size_t(w_) * std::size_t(h_), fill) {}
    float& at(int x, int y) noexcept { return v[std::size_t(y) * std::size_t(w) + std::size_t(x)]; }
    float at(int x, int y) const noexcept { return v[std::size_t(y) * std::size_t(w) + std::size_t(x)]; }
};
using Rgb = std::array<Plane, 3>;

template <class F>
void rows(int h, F&& fn) {   // fn(y0, y1) over disjoint row ranges
    const int workers = detail::worker_count(std::size_t(h), 8);
    detail::parallel_chunks(std::size_t(h), workers, [&](int, std::size_t b, std::size_t e) { fn(int(b), int(e)); });
}

int reflect101(int i, int n) noexcept {
    if (n == 1) return 0;
    while (i < 0 || i >= n) {
        if (i < 0) i = -i;
        if (i >= n) i = 2 * n - 2 - i;
    }
    return i;
}

std::vector<float> gauss_kernel(float sigma) {
    const int r = std::max(1, int(std::ceil(4.0f * sigma)));
    std::vector<float> k(std::size_t(2 * r + 1));
    double s = 0.0;
    for (int i = -r; i <= r; ++i) s += (k[std::size_t(i + r)] = float(std::exp(-0.5 * double(i) * i / (double(sigma) * sigma))));
    for (float& x : k) x = float(x / s);
    return k;
}

// Separable Gaussian, borders reflected (OpenCV's BORDER_REFLECT_101).
// A5 (11 Dec 2026): the horizontal pass runs the taps outside and the pixels inside, as the vertical pass
// always did, so the compiler uses vector instructions on the pixels whose taps all fall inside the row;
// only the r pixels at each end read through the reflected index. Every pixel still adds the same products
// in the same order (0, then tap 0, 1, 2 ...) and the build keeps multiplies and adds apart (-ffp-contract=off;
// MSVC's /fp:precise), so the result is the same float for float as before. With the envelope below: a 1080p
// frame 29-35 % sooner, 4K 13 % (the A5 bench, 11 Dec; 4K's time is the veil smoothing's exp() taps).
Plane gauss(const Plane& in, float sigma) {
    if (sigma <= 0.0f) return in;
    const auto k = gauss_kernel(sigma);
    const int n = int(k.size()), r = n / 2, w = in.w;
    const int x_lo = std::min(r, w), x_hi = std::max(x_lo, w - r);   // [x_lo, x_hi): every tap inside the row
    Plane tmp(in.w, in.h), out(in.w, in.h);
    rows(in.h, [&](int y0, int y1) {
        std::vector<int> xi(std::size_t(w + 2 * r));
        for (int x = -r; x < w + r; ++x) xi[std::size_t(x + r)] = reflect101(x, w);
        auto edge = [&](const float* src, float* dst, int x) {
            float s = 0.0f;
            for (int i = 0; i < n; ++i) s += k[std::size_t(i)] * src[xi[std::size_t(x + i)]];
            dst[x] = s;
        };
        for (int y = y0; y < y1; ++y) {
            const float* src = &in.v[std::size_t(y) * std::size_t(w)];
            float* dst = &tmp.v[std::size_t(y) * std::size_t(w)];
            for (int x = 0; x < x_lo; ++x) edge(src, dst, x);
            for (int x = x_hi; x < w; ++x) edge(src, dst, x);
            std::fill(dst + x_lo, dst + x_hi, 0.0f);
            for (int i = 0; i < n; ++i) {
                const float kk = k[std::size_t(i)];
                const int off = i - r;
                for (int x = x_lo; x < x_hi; ++x) dst[x] += kk * src[x + off];
            }
        }
    });
    rows(in.h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float* dst = &out.v[std::size_t(y) * std::size_t(in.w)];
            std::fill(dst, dst + in.w, 0.0f);
            for (int i = 0; i < n; ++i) {
                const float* src = &tmp.v[std::size_t(reflect101(y + i - r, in.h)) * std::size_t(in.w)];
                const float kk = k[std::size_t(i)];
                for (int x = 0; x < in.w; ++x) dst[x] += kk * src[x];
            }
        }
    });
    return out;
}

// Grey dilation by a (2r+1) square, separable.
Plane max_filter(const Plane& in, int r) {
    if (r <= 0) return in;
    Plane tmp(in.w, in.h), out(in.w, in.h);
    rows(in.h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < in.w; ++x) {
                float m = -std::numeric_limits<float>::infinity();
                for (int i = std::max(0, x - r); i <= std::min(in.w - 1, x + r); ++i) m = std::max(m, in.at(i, y));
                tmp.at(x, y) = m;
            }
    });
    rows(in.h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < in.w; ++x) {
                float m = -std::numeric_limits<float>::infinity();
                for (int i = std::max(0, y - r); i <= std::min(in.h - 1, y + r); ++i) m = std::max(m, tmp.at(x, i));
                out.at(x, y) = m;
            }
    });
    return out;
}

// Chamfer (3-4) distance to the nearest pixel with mask true, in pixels.
Plane distance_to(const std::vector<std::uint8_t>& mask, int w, int h) {
    constexpr float kBig = 1e9f;
    Plane d(w, h, kBig);
    for (std::size_t i = 0; i < mask.size(); ++i)
        if (mask[i]) d.v[i] = 0.0f;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float v = d.at(x, y);
            if (x > 0) v = std::min(v, d.at(x - 1, y) + 3.0f);
            if (y > 0) {
                v = std::min(v, d.at(x, y - 1) + 3.0f);
                if (x > 0) v = std::min(v, d.at(x - 1, y - 1) + 4.0f);
                if (x + 1 < w) v = std::min(v, d.at(x + 1, y - 1) + 4.0f);
            }
            d.at(x, y) = v;
        }
    for (int y = h - 1; y >= 0; --y)
        for (int x = w - 1; x >= 0; --x) {
            float v = d.at(x, y);
            if (x + 1 < w) v = std::min(v, d.at(x + 1, y) + 3.0f);
            if (y + 1 < h) {
                v = std::min(v, d.at(x, y + 1) + 3.0f);
                if (x + 1 < w) v = std::min(v, d.at(x + 1, y + 1) + 4.0f);
                if (x > 0) v = std::min(v, d.at(x - 1, y + 1) + 4.0f);
            }
            d.at(x, y) = v;
        }
    for (float& v : d.v) v = v >= kBig ? kBig : v / 3.0f;
    return d;
}

// Bicubic (a = -0.75, pixel centres, edges replicated): OpenCV's INTER_CUBIC upsampling.
Plane resize_cubic(const Plane& in, int W, int H) {
    Plane out(W, H);
    auto cub = [](float t, float* c) {
        constexpr float A = -0.75f;
        const float x0 = t + 1.0f, x1 = t, x2 = 1.0f - t;
        c[0] = ((A * x0 - 5 * A) * x0 + 8 * A) * x0 - 4 * A;
        c[1] = ((A + 2) * x1 - (A + 3)) * x1 * x1 + 1;
        c[2] = ((A + 2) * x2 - (A + 3)) * x2 * x2 + 1;
        c[3] = 1.0f - c[0] - c[1] - c[2];
    };
    const float sx = float(in.w) / float(W), sy = float(in.h) / float(H);
    rows(H, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float fy = (float(y) + 0.5f) * sy - 0.5f;
            const int iy = int(std::floor(fy));
            float cy[4];
            cub(fy - float(iy), cy);
            for (int x = 0; x < W; ++x) {
                const float fx = (float(x) + 0.5f) * sx - 0.5f;
                const int ix = int(std::floor(fx));
                float cx[4];
                cub(fx - float(ix), cx);
                float s = 0.0f;
                for (int j = 0; j < 4; ++j) {
                    const int yy = std::clamp(iy - 1 + j, 0, in.h - 1);
                    float r = 0.0f;
                    for (int i = 0; i < 4; ++i) r += cx[i] * in.at(std::clamp(ix - 1 + i, 0, in.w - 1), yy);
                    s += cy[j] * r;
                }
                out.at(x, y) = s;
            }
        }
    });
    return out;
}

Plane luma(const Rgb& c) {
    Plane y(c[0].w, c[0].h);
    for (std::size_t i = 0; i < y.v.size(); ++i) y.v[i] = kLuma[0] * c[0].v[i] + kLuma[1] * c[1].v[i] + kLuma[2] * c[2].v[i];
    return y;
}

float percentile(std::vector<float> v, double q) {
    if (v.empty()) return 0.0f;
    const std::size_t k = std::min(v.size() - 1, std::size_t(q * double(v.size() - 1) + 0.5));
    std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(k), v.end());
    return v[k];
}

// The prototype's asymmetric lower envelope (rs_sep.lower_envelope), levels relative to the region.
Rgb lower_envelope(const Rgb& I, float sigma, int iters, float d_abs, float d_rel) {
    const Plane Y = luma(I);
    Rgb S, cap;
    for (int c = 0; c < 3; ++c) {
        S[std::size_t(c)] = gauss(I[std::size_t(c)], sigma);
        cap[std::size_t(c)] = gauss(I[std::size_t(c)], 1.0f);
    }
    // A5 (11 Dec 2026): the per-pixel steps run over all cores (each pixel on its own: the same result).
    const std::size_t N = Y.v.size();
    auto each = [N](auto&& fn) {
        detail::parallel_chunks(N, detail::worker_count(N), [&](int, std::size_t b, std::size_t e) {
            for (std::size_t i = b; i < e; ++i) fn(i);
        });
    };
    Plane w(Y.w, Y.h);
    Rgb wi;
    for (auto& p : wi) p = Plane(Y.w, Y.h);
    for (int it = 0; it < iters; ++it) {
        each([&](std::size_t i) {
            const float sy = kLuma[0] * S[0].v[i] + kLuma[1] * S[1].v[i] + kLuma[2] * S[2].v[i];
            float wv = (Y.v[i] <= sy + d_abs + d_rel * sy) ? 1.0f : 0.02f;
            if (Y.v[i] > sy) wv *= 0.25f;
            w.v[i] = wv;
            for (int c = 0; c < 3; ++c) wi[std::size_t(c)].v[i] = I[std::size_t(c)].v[i] * wv;
        });
        const Plane den = gauss(w, sigma);
        for (int c = 0; c < 3; ++c) {
            const Plane num = gauss(wi[std::size_t(c)], sigma);
            auto& Sc = S[std::size_t(c)];
            const auto& capc = cap[std::size_t(c)];
            each([&](std::size_t i) { Sc.v[i] = std::min(num.v[i] / std::max(den.v[i], 1e-6f), capc.v[i] + d_abs); });
        }
    }
    return S;
}

// Stateless Gaussian noise: the same pixel, seed and salt give the same number on every platform.
float noise_at(std::uint32_t seed, int x, int y, std::uint32_t salt) noexcept {
    auto mix = [](std::uint64_t z) {
        z += 0x9e3779b97f4a7c15ull;
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    };
    const std::uint64_t h = mix((std::uint64_t(seed) << 32) ^ (std::uint64_t(std::uint32_t(x)) << 16) ^ std::uint64_t(std::uint32_t(y)) ^
                                (std::uint64_t(salt) << 48));
    const double u1 = (double(h >> 11) + 0.5) / 9007199254740992.0;
    const double u2 = (double(mix(h) >> 11) + 0.5) / 9007199254740992.0;
    return float(std::sqrt(-2.0 * std::log(u1)) * std::cos(6.283185307179586 * u2));
}

// Film-like grain: white noise blurred 0.6 px (scaled), unit standard deviation.
Plane grain(int w, int h, std::uint32_t seed, std::uint32_t salt, float sigma) {
    Plane n(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) n.at(x, y) = noise_at(seed, x, y, salt);
    if (sigma <= 0.0f) return n;
    const auto k = gauss_kernel(sigma);
    double s2 = 0.0;
    for (float v : k) s2 += double(v) * v;
    const float gain = float(1.0 / s2);   // std of a separable blur of unit noise is sum(k^2)
    Plane g = gauss(n, sigma);
    for (float& v : g.v) v *= gain;
    return g;
}

// The curve read at a continuous code: scene-linear (diffuse white 1.0), as the app reads the source.
struct CodeCurve {
    SourceCurve curve;
    bool video;
    int bits;
    float scene(float code01) const noexcept {
        code01 = std::clamp(code01, 0.0f, 1.0f);
        const float display = video ? (code01 < 0.081f ? code01 / 4.5f : std::pow((code01 + 0.099f) / 1.099f, 1.0f / 0.45f))
                                    : srgb_to_linear(code01);
        return source_curve_inverse(curve, display);
    }
    float step(float code01) const noexcept {
        const float d = 1.0f / float((1u << bits) - 1u);
        const float c = std::min(code01, 1.0f - d);   // the top code steps like the one below it
        return scene(c + d) - scene(c);
    }
};

// Tables for the code step at any code and at any scene level (the grain's slope).
struct StepTables {
    static constexpr int kN = 4096;
    std::array<float, kN + 1> step_at_code{}, scene_at_code{};
    explicit StepTables(const CodeCurve& cc) {
        for (int i = 0; i <= kN; ++i) {
            const float c = float(i) / float(kN);
            step_at_code[std::size_t(i)] = cc.step(c);
            scene_at_code[std::size_t(i)] = cc.scene(c);
        }
        for (int i = 1; i <= kN; ++i)   // monotone for the inverse lookup
            scene_at_code[std::size_t(i)] = std::max(scene_at_code[std::size_t(i)], scene_at_code[std::size_t(i - 1)]);
    }
    float step(float code01) const noexcept {
        return step_at_code[std::size_t(std::clamp(int(std::lround(code01 * kN)), 0, kN))];
    }
    float step_at_scene(float scene) const noexcept {
        const auto it = std::lower_bound(scene_at_code.begin(), scene_at_code.end(), scene);
        const int i = std::clamp(int(it - scene_at_code.begin()), 0, kN);
        return step_at_code[std::size_t(i)];
    }
};

// Normalised-convolution pyramid: a smooth continuation of the surroundings into the holes (w = 0). `fallback`
// (the weighted mean of the whole area) is what a cell gets if no level above it saw anything.
Plane push_pull(const Plane& v, const Plane& w, float fallback) {
    bool full = true;
    for (float x : w.v)
        if (x < 0.99f) { full = false; break; }
    if (full) return v;
    if (v.w < 2 && v.h < 2) {
        Plane out = v;
        for (std::size_t i = 0; i < out.v.size(); ++i) out.v[i] = w.v[i] * v.v[i] + (1 - w.v[i]) * fallback;
        return out;
    }
    const int w2 = (v.w + 1) / 2, h2 = (v.h + 1) / 2;
    Plane vd(w2, h2), wd(w2, h2);
    for (int y = 0; y < h2; ++y)
        for (int x = 0; x < w2; ++x) {
            double sv = 0.0, sw = 0.0;
            for (int j = 0; j < 2; ++j)
                for (int i = 0; i < 2; ++i) {
                    const int xx = std::min(2 * x + i, v.w - 1), yy = std::min(2 * y + j, v.h - 1);
                    sv += double(v.at(xx, yy)) * w.at(xx, yy);
                    sw += w.at(xx, yy);
                }
            wd.at(x, y) = float(std::min(sw, 1.0));   // 4 x the mean weight, capped
            vd.at(x, y) = sw > 1e-9 ? float(sv / sw) : fallback;
        }
    const Plane coarse = push_pull(vd, wd, fallback);
    Plane out(v.w, v.h);
    for (int y = 0; y < v.h; ++y)
        for (int x = 0; x < v.w; ++x) {
            const float fx = std::clamp((float(x) + 0.5f) * 0.5f - 0.5f, 0.0f, float(w2 - 1));
            const float fy = std::clamp((float(y) + 0.5f) * 0.5f - 0.5f, 0.0f, float(h2 - 1));
            const int x0 = int(fx), y0 = int(fy), x1 = std::min(x0 + 1, w2 - 1), y1 = std::min(y0 + 1, h2 - 1);
            const float tx = fx - float(x0), ty = fy - float(y0);
            const float up = (1 - ty) * ((1 - tx) * coarse.at(x0, y0) + tx * coarse.at(x1, y0)) +
                             ty * ((1 - tx) * coarse.at(x0, y1) + tx * coarse.at(x1, y1));
            const float wi = w.at(x, y);
            out.at(x, y) = wi * v.at(x, y) + (1 - wi) * up;
        }
    return out;
}

struct Box {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // [x0, x1) x [y0, y1)
    bool empty() const noexcept { return x1 <= x0 || y1 <= y0; }
};
Box bbox(const Plane& p, float above, int pad) {
    Box b{p.w, p.h, 0, 0};
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x)
            if (p.at(x, y) > above) {
                b.x0 = std::min(b.x0, x); b.y0 = std::min(b.y0, y);
                b.x1 = std::max(b.x1, x + 1); b.y1 = std::max(b.y1, y + 1);
            }
    if (b.empty()) return {};
    return {std::max(0, b.x0 - pad), std::max(0, b.y0 - pad), std::min(p.w, b.x1 + pad), std::min(p.h, b.y1 + pad)};
}
Plane crop(const Plane& p, const Box& b) {
    Plane o(b.x1 - b.x0, b.y1 - b.y0);
    for (int y = b.y0; y < b.y1; ++y)
        std::copy(&p.v[std::size_t(y) * std::size_t(p.w) + std::size_t(b.x0)], &p.v[std::size_t(y) * std::size_t(p.w) + std::size_t(b.x1)],
                  &o.v[std::size_t(y - b.y0) * std::size_t(o.w)]);
    return o;
}

// 1.5 row 59: a value that is not finite reads as 0, so it does not spread through the envelopes and blurs (its pixel
// is left out of the region by stage_frame, so the result there is the master's own value).
Rgb planes_of(const SceneImage709& img) {
    Rgb r;
    for (int c = 0; c < 3; ++c) {
        r[std::size_t(c)] = Plane(img.width(), img.height());
        const float* src = img.buffer().plane(c);
        std::transform(src, src + img.buffer().plane_size(), r[std::size_t(c)].v.begin(),
                       [](float v) { return std::isfinite(v) ? v : 0.0f; });
    }
    return r;
}

struct Stage {
    int W = 0, H = 0;
    std::size_t N = 0, inside = 0;
    double region_pct = 0.0;
    const float* top = nullptr;
    float sf = 1.0f, ref = 1.0f, grain_codes = 0.35f, grain_sigma = 0.6f;
    CodeCurve cc{SourceCurve::Bt1886Shoulder, false, 8};
    std::unique_ptr<StepTables> tables;
    Rgb I, B;
    Plane Y, M, g, gd;
    std::vector<float> region, generated;
};

// One frame up to the fill: Base with the veil taken off, the lost-code weight, the region. Shot mode
// runs this on every frame (no grain: the temporal filter puts it back), Frame mode adds the fill.
bool stage_frame(Stage& S, const SceneImage709& master, const ReflectionSource& source,
                 const std::vector<float>& region_in, const ReflectionSettings& st, std::uint32_t seed, bool grain_now) {
    const int W = master.width(), H = master.height();
    const std::size_t N = std::size_t(W) * std::size_t(H);
    S.W = W; S.H = H; S.N = N; S.top = source.top;
    S.generated.assign(N, 0.0f);
    S.region.assign(N, 0.0f);
    if (region_in.size() != N || W < 8 || H < 8) return false;
    for (std::size_t i = 0; i < N; ++i) S.region[i] = std::clamp(region_in[i], 0.0f, 1.0f);
    // 1.5 row 59: a pixel the master holds as NaN or infinity is left out of the region: it keeps the master's value.
    for (int c = 0; c < 3; ++c) {
        const float* m = master.buffer().plane(c);
        for (std::size_t i = 0; i < N; ++i)
            if (!std::isfinite(m[i])) S.region[i] = 0.0f;
    }
    std::size_t inside = 0;
    for (float r : S.region) inside += r > 0.5f;
    S.inside = inside;
    S.region_pct = 100.0 * double(inside) / double(N);
    if (inside == 0) return false;

    const Rgb I = planes_of(master);
    const Plane Y = luma(I);
    const Plane M = [&] { Plane m(W, H); m.v = S.region; return m; }();
    const float sf = float(H) / 1080.0f;                                   // full-res radii, as at 1080
    const int f = std::max(1, int(std::lround(double(H) / kWorkRows)));     // working grid: block minimum
    const int w2 = (W + f - 1) / f, h2 = (H + f - 1) / f;
    const float s2 = float(h2) / float(kWorkRows);                          // working radii, as at 540 rows

    // Working grid
    Rgb I2;
    for (int c = 0; c < 3; ++c) {
        I2[std::size_t(c)] = Plane(w2, h2, std::numeric_limits<float>::infinity());
        auto& P = I2[std::size_t(c)];
        const auto& full = I[std::size_t(c)];
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) P.at(x / f, y / f) = std::min(P.at(x / f, y / f), full.at(x, y));
    }
    Plane M2(w2, h2);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) M2.at(x / f, y / f) = std::max(M2.at(x / f, y / f), M.at(x, y));

    // Levels relative to the reflection's own peak (the p99 of a quick envelope inside the region): the
    // prototype's 0.004 / 0.15 / 0.4 / 1e-3 at 002's peak of 3.3, so any exposure or reflection strength scales.
    float ref = 0.0f;
    {
        const Rgb Sq = lower_envelope(I2, 6.0f * s2, 4, 0.0f, 0.08f);
        const Plane SqY = luma(Sq);
        std::vector<float> r;
        for (std::size_t i = 0; i < SqY.v.size(); ++i)
            if (M2.v[i] > 0.5f) r.push_back(SqY.v[i]);
        ref = std::max(percentile(std::move(r), 0.99), 1e-4f);
    }
    const float d_abs = 0.004f / kRefPeak * ref;
    // The ring just outside the region (working grid): its bright level says what the dial itself reaches.
    std::vector<std::uint8_t> m2mask(std::size_t(w2) * std::size_t(h2));
    for (std::size_t i = 0; i < m2mask.size(); ++i) m2mask[i] = M2.v[i] > 0.5f;
    const Plane ring_d = distance_to(m2mask, w2, h2);
    auto in_ring = [&](int x, int y) { const float dd = ring_d.at(x, y); return dd > 0.0f && dd <= 24.0f * s2 && M2.at(x, y) < 0.05f; };
    float ring_p90 = -1.0f;
    {
        std::vector<float> lv;
        for (int y = 0; y < h2; ++y)
            for (int x = 0; x < w2; ++x)
                if (in_ring(x, y)) lv.push_back(I2[0].at(x, y) * kLuma[0] + I2[1].at(x, y) * kLuma[1] + I2[2].at(x, y) * kLuma[2]);
        if (lv.size() >= 16) ring_p90 = std::max(percentile(std::move(lv), 0.9), 1e-5f);
    }
    // The tight fit is for a reflection's own rim: only where the envelope stands well above both the reflection's
    // scale (0.15 - 0.4 at 002's peak of 3.3) and the brightest dial around the region (2 - 5 x its p90), never on
    // the dial's own bright parts when there is no reflection.
    const float rim_lo = std::max(0.15f / kRefPeak * ref, ring_p90 > 0.0f ? 2.0f * ring_p90 : 0.0f);
    const float rim_hi = std::max(0.4f / kRefPeak * ref, ring_p90 > 0.0f ? 5.0f * ring_p90 : 0.0f);
    const Rgb Sb = lower_envelope(I2, 6.0f * s2, 25, d_abs, 0.08f);
    const Rgb St = lower_envelope(I2, 2.0f * s2, 15, d_abs, 0.08f);
    const Plane SbY = luma(Sb);
    Plane steep(w2, h2);
    {
        Plane Lg(w2, h2);
        // 1.5 row 59: a level below 0 (a colour outside Rec.709) gave log2 of a negative, NaN, which the blur spread
        for (std::size_t i = 0; i < Lg.v.size(); ++i) Lg.v[i] = std::log2(std::max(SbY.v[i], 0.0f) + 1e-3f * ref / kRefPeak);
        for (int y = 0; y < h2; ++y)
            for (int x = 0; x < w2; ++x) {
                auto at = [&](int xx, int yy) { return Lg.at(reflect101(xx, w2), reflect101(yy, h2)); };
                const float gx = (at(x + 1, y - 1) + 2 * at(x + 1, y) + at(x + 1, y + 1) - at(x - 1, y - 1) - 2 * at(x - 1, y) - at(x - 1, y + 1)) / 8.0f;
                const float gy = (at(x - 1, y + 1) + 2 * at(x, y + 1) + at(x + 1, y + 1) - at(x - 1, y - 1) - 2 * at(x, y - 1) - at(x + 1, y - 1)) / 8.0f;
                steep.at(x, y) = std::sqrt(gx * gx + gy * gy) * s2;   // per 540-row pixel
            }
        steep = gauss(steep, 3.0f * s2);
    }
    Rgb S2;
    for (int c = 0; c < 3; ++c) {
        S2[std::size_t(c)] = Plane(w2, h2);
        for (std::size_t i = 0; i < SbY.v.size(); ++i) {
            const float a = smoothstep(steep.v[i], 0.03f, 0.08f) *
                            smoothstep(SbY.v[i], rim_lo, rim_hi);
            const float b = Sb[std::size_t(c)].v[i], t = St[std::size_t(c)].v[i];
            S2[std::size_t(c)].v[i] = a * std::max(t, b) + (1 - a) * b;
        }
    }
    // The dial's floor, from the same ring.
    float floor_level = 0.0f;
    {
        const Plane S2Y = luma(S2);
        std::vector<float> fl;
        for (int y = 0; y < h2; ++y)
            for (int x = 0; x < w2; ++x)
                if (in_ring(x, y)) fl.push_back(S2Y.at(x, y));
        if (fl.size() >= 16) {
            floor_level = percentile(std::move(fl), 0.25);
        } else {   // the region fills the frame: its own darkest envelope
            std::vector<float> r;
            for (std::size_t i = 0; i < S2Y.v.size(); ++i)
                if (M2.v[i] > 0.5f) r.push_back(S2Y.v[i]);
            floor_level = percentile(std::move(r), 0.05);
        }
    }
    if (ring_p90 <= 0.0f) ring_p90 = ref;
    // Block-minimum working values were taken from 2x2 at 1080; the ring p90 is read there too (a touch darker
    // than full res, as the prototype's ring on the block-min grid).
    const float sigma_dial = st.detail * ring_p90;

    // Full resolution
    const CodeCurve cc{source.curve, source.own_codes && reads_video_codes(source.curve), std::clamp(source.bits, 1, 16)};
    S.tables = std::make_unique<StepTables>(cc);
    const StepTables& tables = *S.tables;
    const float top_code = 1.0f - 1.0f / float((1u << cc.bits) - 1u) - 1e-6f;
    Plane g(W, H);
    if (source.top) {
        for (std::size_t i = 0; i < N; ++i) {
            const float t = source.top[i];
            g.v[i] = t >= top_code ? 1.0f : smoothstep(tables.step(t) / sigma_dial, 0.6f, 2.0f);
        }
        g = gauss(g, 1.0f * sf);
        for (std::size_t i = 0; i < N; ++i) g.v[i] = std::clamp(g.v[i], 0.0f, 1.0f) * M.v[i];
    }
    Rgb Sf;
    for (int c = 0; c < 3; ++c) Sf[std::size_t(c)] = resize_cubic(S2[std::size_t(c)], W, H);
    Rgb Ilp;
    for (int c = 0; c < 3; ++c) Ilp[std::size_t(c)] = gauss(I[std::size_t(c)], 1.5f * sf);
    Rgb B = I, Sv;
    for (int c = 0; c < 3; ++c) Sv[std::size_t(c)] = Plane(W, H);
    for (std::size_t i = 0; i < N; ++i) {
        if (M.v[i] <= 0.0f) continue;
        // Use a shared threshold so a saturated object alone cannot trigger
        // the stronger protection reserved for bright, nearly white glare.
        const float glare = st.protect_shadows
            ? smoothstep(std::min({I[0].v[i], I[1].v[i], I[2].v[i]}), 0.15f, 0.65f) : 0.0f;
        const float knee = 0.92f - 0.27f * glare;
        for (int c = 0; c < 3; ++c) {
            const float sraw = std::max(Sf[std::size_t(c)].v[i] - floor_level, 0.0f);
            const float sadj = sraw + g.v[i] * std::max(Ilp[std::size_t(c)].v[i] - sraw, 0.0f);
            const float iv = I[std::size_t(c)].v[i];
            float sv = std::min(M.v[i] * sadj, iv);
            // A smooth estimate can exceed the actual light at a dark texture
            // sample. Roll off the last part of the subtraction instead of
            // flattening every such channel to zero. Leave lost cores alone.
            if (st.protect_shadows && iv > 0.0f && sv > knee * iv) {
                const float over = sv / iv - knee;
                const float reduced = iv * (knee + over / (1.0f + over / (0.11f + 0.34f * glare)));
                sv += (reduced - sv) * (1.0f - g.v[i]);
            }
            Sv[std::size_t(c)].v[i] = sv;
            B[std::size_t(c)].v[i] = iv - sv;
        }
    }

    // Veil noise: edge-preserving smoothing of Base's luma (colour sigma = the local code noise), normalised chroma,
    // dial-level grain back on, in proportion to how much of the pixel was veil.
    const Box roi = bbox(M, 0.0f, int(std::ceil(12.0f * sf)));
    const float grain_gain = grain_now ? 1.0f : 0.0f;
    const float grain_sigma = 0.6f * sf;
    float grain_codes = 0.35f * float((1u << cc.bits) - 1u) / 255.0f;   // fallback: the 002 dial's, in this depth's codes
    if (st.denoise > 0.0f && !roi.empty()) {
        const Plane Yr = luma(B);
        Plane a(W, H);
        for (std::size_t i = 0; i < N; ++i) {
            if (M.v[i] <= 0.0f) continue;
            const float svy = Sv[0].v[i] * kLuma[0] + Sv[1].v[i] * kLuma[1] + Sv[2].v[i] * kLuma[2];
            const float ily = Ilp[0].v[i] * kLuma[0] + Ilp[1].v[i] * kLuma[1] + Ilp[2].v[i] * kLuma[2];
            a.v[i] = st.denoise * smoothstep(svy / std::max(ily, 1e-4f), 0.35f, 0.85f) * (1.0f - g.v[i]);
        }
        const Plane Yc = crop(Yr, roi);
        const Plane wy = gauss(Yc, 6.0f * sf);
        Rgb ch;
        for (int c = 0; c < 3; ++c) ch[std::size_t(c)] = gauss(crop(B[std::size_t(c)], roi), 6.0f * sf);
        const Plane n = grain(roi.x1 - roi.x0, roi.y1 - roi.y0, seed, 1u, grain_sigma);
        const int r = std::max(1, int(std::lround(5.0f * sf)));
        const float ss = 4.0f * sf;
        std::vector<float> wsp(std::size_t((2 * r + 1) * (2 * r + 1)));
        for (int j = -r; j <= r; ++j)
            for (int i = -r; i <= r; ++i) wsp[std::size_t((j + r) * (2 * r + 1) + (i + r))] = std::exp(-0.5f * float(i * i + j * j) / (ss * ss));
        const int cw = roi.x1 - roi.x0, chh = roi.y1 - roi.y0;
        Rgb out = B;
        rows(chh, [&](int y0, int y1) {
            for (int yy = y0; yy < y1; ++yy)
                for (int xx = 0; xx < cw; ++xx) {
                    const int x = xx + roi.x0, y = yy + roi.y0;
                    const std::size_t i = std::size_t(y) * std::size_t(W) + std::size_t(x);
                    const float ai = a.v[i];
                    if (ai <= 1e-4f) continue;
                    const float yc = Yc.at(xx, yy);
                    const float sc = std::clamp(1.5f * tables.step(source.top ? source.top[i] : 0.5f), 1e-5f, 10.0f);
                    double sw = 0.0, sv = 0.0;
                    for (int j = -r; j <= r; ++j) {
                        const int y2 = std::clamp(yy + j, 0, chh - 1);
                        for (int k = -r; k <= r; ++k) {
                            const int x2 = std::clamp(xx + k, 0, cw - 1);
                            const float q = Yc.at(x2, y2), d = (q - yc) / sc;
                            const float wv = wsp[std::size_t((j + r) * (2 * r + 1) + (k + r))] * std::exp(-0.5f * d * d);
                            sw += wv; sv += double(wv) * q;
                        }
                    }
                    const float yd = std::max(float(sv / sw), 0.0f);
                    const float yg = std::max(yd + tables.step_at_scene(yd) * grain_codes * n.at(xx, yy) * grain_gain, 0.0f);
                    const float wyv = std::max(wy.at(xx, yy), 1e-5f);
                    for (int c = 0; c < 3; ++c) {
                        const float bden = yg * std::clamp(ch[std::size_t(c)].at(xx, yy) / wyv, 0.0f, 4.0f);
                        out[std::size_t(c)].v[i] = std::min((1 - ai) * B[std::size_t(c)].v[i] + ai * bden, I[std::size_t(c)].v[i]);
                    }
                }
        });
        B = std::move(out);
    }

    S.cc = cc; S.sf = sf; S.ref = ref; S.grain_codes = grain_codes; S.grain_sigma = grain_sigma;
    S.I = I; S.Y = Y; S.M = M; S.B = std::move(B); S.g = std::move(g);
    return true;
}

// Where the codes are lost, grown 9 px (at 1080) and feathered 3 px so the fit's lag ring is covered; 0 outside the region.
Plane lost_weight(const Stage& S) {
    Plane gd = gauss(max_filter(S.g, int(std::lround(9.0f * S.sf))), 3.0f * S.sf);
    for (std::size_t i = 0; i < S.N; ++i) gd.v[i] = std::clamp(gd.v[i], 0.0f, 1.0f) * S.M.v[i];
    return gd;
}

// The lost area of one frame: a smooth continuation of its clean surroundings + grain (Frame mode).
void fill_frame(Stage& S, std::uint32_t seed) {
    const int W = S.W;
    const float sf = S.sf;
    Rgb& B = S.B;
    const Rgb& I = S.I;
    const CodeCurve& cc = S.cc;
    const StepTables& tables = *S.tables;
    float& grain_codes = S.grain_codes;
    const float grain_sigma = S.grain_sigma;
    // Lost area: nothing under the reflection. A smooth continuation of the clean surroundings + grain.
    Plane gd = lost_weight(S);
    const Box hole = bbox(gd, 0.01f, int(std::ceil(40.0f * sf)));
    if (!hole.empty()) {
        const int cw = hole.x1 - hole.x0, chh = hole.y1 - hole.y0;
        Plane wseen(cw, chh);
        for (int y = 0; y < chh; ++y)
            for (int x = 0; x < cw; ++x) {
                const float c = 1.0f - gd.at(x + hole.x0, y + hole.y0);
                wseen.at(x, y) = std::clamp((c * c * c * c - 0.5f) * 4.0f, 0.0f, 1.0f);
            }
        // grain of the clean dial right beside the lost area, in codes
        if (S.top) {
            Plane tc(cw, chh);
            for (int y = 0; y < chh; ++y)
                for (int x = 0; x < cw; ++x) tc.at(x, y) = S.top[std::size_t(y + hole.y0) * std::size_t(W) + std::size_t(x + hole.x0)];
            const Plane tl = gauss(tc, 1.5f * sf);
            std::vector<float> dev;
            for (std::size_t i = 0; i < tc.v.size(); ++i)
                if (wseen.v[i] > 0.99f) dev.push_back(std::fabs(tc.v[i] - tl.v[i]) * float((1u << cc.bits) - 1u));
            if (dev.size() > 200) grain_codes = 1.4826f * percentile(dev, 0.5);
        }
        Rgb fill;
        for (int c = 0; c < 3; ++c) {
            Plane lv(cw, chh);
            for (int y = 0; y < chh; ++y)
                for (int x = 0; x < cw; ++x) lv.at(x, y) = std::log2(std::max(B[std::size_t(c)].at(x + hole.x0, y + hole.y0), 1e-4f));
            double sv = 0.0, sw = 0.0;
            for (std::size_t i = 0; i < lv.v.size(); ++i) { sv += double(lv.v[i]) * wseen.v[i]; sw += wseen.v[i]; }
            fill[std::size_t(c)] = push_pull(lv, wseen, sw > 0.0 ? float(sv / sw) : std::log2(1e-4f));
        }
        const Plane n = grain(cw, chh, seed, 2u, grain_sigma);
        for (int y = 0; y < chh; ++y)
            for (int x = 0; x < cw; ++x) {
                const std::size_t i = std::size_t(y + hole.y0) * std::size_t(W) + std::size_t(x + hole.x0);
                const float gdi = gd.v[i];
                if (gdi <= 0.0f) continue;
                float f3[3], fy = 0.0f;
                for (int c = 0; c < 3; ++c) fy += kLuma[c] * (f3[c] = std::exp2(fill[std::size_t(c)].at(x, y)));
                const float gy = std::max(fy + tables.step_at_scene(fy) * grain_codes * n.at(x, y), 0.0f);
                for (int c = 0; c < 3; ++c) {
                    const float fv = fy > 1e-6f ? f3[c] * gy / fy : gy;
                    auto& b = B[std::size_t(c)].v[i];
                    b = std::min((1 - gdi) * b + gdi * fv, I[std::size_t(c)].v[i]);
                }
                S.generated[i] = gdi;
            }
    }

    S.gd = std::move(gd);
}

// The full mode works in the same scene-linear space as the ordinary split.
// Match the surface outside the artist's window, then borrow only where an
// aligned, visibly clearer source exists. Never feed a reconstruction back.
void recover_previous(Stage& s, const SceneImage709& master, const ReflectionSettings& st,
                      ReflectionLayers& layers) {
    if (!st.history || !s.top) return;
    auto& prev = *st.history;
    const int w = s.W, h = s.H;
    if (prev.index >= 0 && st.frame > 0 && prev.index == st.frame - 1 &&
        prev.source.width() == w && prev.source.height() == h && prev.top.size() == s.N) {
        const auto m = estimate_dial_motion(master, prev.source, s.region);
        auto match = [&](int x, int y) -> int {
            const double u = m[0]*x + m[1]*y + m[2], v = m[3]*x + m[4]*y + m[5];
            if (!(u >= 0 && u <= w-1 && v >= 0 && v <= h-1)) return -1;
            return int(std::lround(v))*w + int(std::lround(u));
        };
        // Reject cuts, pans without enough overlap and poorly aligned shots.
        int tested = 0, agreed = 0;
        const int stride = std::max(1, h / 90);
        for (int y = 0; y < h; y += stride) for (int x = 0; x < w; x += stride) {
            const int i = y*w+x, j = match(x,y);
            if (s.region[i] > 0.05f || j < 0) continue;
            ++tested;
            if (std::abs(prev.top[j] - s.top[i]) < 0.045f) ++agreed;
        }
        if (tested >= 64 && agreed >= 0.82 * tested) {
            std::size_t borrowed = 0;
            for (int y = 1; y < h-1; ++y) for (int x = 1; x < w-1; ++x) {
                const int i = y*w+x;
                if (s.region[i] <= 0 || s.top[i] < 0.40f || s.generated[i] <= 0.01f) continue;
                const int j = match(x,y);
                if (j < 0 || prev.top[j] > 0.89f || !(s.top[i] - prev.top[j] > 0.10f)) continue;
                // Require support around the point. Never replace an isolated
                // edge or move a dark foreground object into the next frame.
                int support = 0;
                bool valid = true;
                for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                    const int k = match(x+dx,y+dy);
                    if (k >= 0 && s.top[i+dy*w+dx] - prev.top[k] > 0.07f) ++support;
                }
                if (support < 8) continue;
                for (int c = 0; c < 3; ++c) {
                    const float old = prev.source.buffer().plane(c)[j];
                    valid &= std::isfinite(old) && old >= 0 && old <= s.I[c].v[i] + 0.001f;
                }
                if (!valid) continue;
                const float lost = s.generated[i];
                // A Gaussian mask rarely reaches exactly one. Fully replace
                // high-confidence holes, keeping the artist's feather intact.
                const float confidence = smoothstep(lost, 0.05f, 0.90f);
                const float weight = s.region[i] * confidence * smoothstep(s.top[i]-prev.top[j], 0.10f, 0.30f);
                for (int c = 0; c < 3; ++c) {
                    const float old = prev.source.buffer().plane(c)[j];
                    auto& b = s.B[c].v[i];
                    // On readable pixels only reduce residual light. Inside a
                    // hole prefer a real observation over spatial continuation.
                    const float target = std::min(b, old) + confidence * std::max(old - b, 0.0f);
                    b += weight * (target - b);
                }
                s.generated[i] *= 1.0f - weight;
                if (s.region[i] > 0.5f && lost > 0.5f && weight > 0.5f) ++borrowed;
            }
            layers.readout.borrowed_pct = 100.0 * double(borrowed) / double(s.inside);
        }
    }
    prev.source = master;
    prev.top.assign(s.top, s.top + s.N);
    prev.index = st.frame;
}

// Base into the layers (outside the region the master's own bytes) and the readout.
void finish(const Stage& S, const SceneImage709& master, ReflectionLayers& L) {
    const std::size_t N = S.N;
    const Plane& M = S.M;
    const Plane& Y = S.Y;
    const Rgb& B = S.B;
    const std::size_t inside = S.inside;
    L.width = S.W; L.height = S.H;
    L.base = master.buffer();
    L.region = S.region;
    L.generated = S.generated;
    L.readout.region_pct = S.region_pct;
    // Write Base; outside the region it is the master's own bytes.
    std::size_t gen = 0, refl = 0;
    for (std::size_t i = 0; i < N; ++i) {
        if (M.v[i] <= 0.0f) continue;
        float by = 0.0f;
        for (int c = 0; c < 3; ++c) {
            const float v = std::max(B[std::size_t(c)].v[i], 0.0f);
            L.base.plane(c)[i] = v;
            by += kLuma[c] * v;
        }
        if (M.v[i] > 0.5f) {
            gen += L.generated[i] > 0.5f;
            refl += (Y.v[i] - by) >= 0.5f * Y.v[i] && Y.v[i] > 0.0f;
        }
    }
    L.readout.generated_pct = 100.0 * double(gen) / double(inside);
    L.readout.recovered_pct = 100.0 - L.readout.generated_pct - L.readout.borrowed_pct;
    L.readout.reflection_pct = 100.0 * double(refl) / double(inside);
}

}  // namespace

float source_code_step(SourceCurve curve, float code01, int bits, bool own_codes) noexcept {
    const CodeCurve cc{curve, own_codes && reads_video_codes(curve), std::clamp(bits, 1, 16)};
    return cc.step(code01);
}

ReflectionLayers separate_reflection(const SceneImage709& master, const ReflectionSource& source,
                                     const std::vector<float>& region_in, const ReflectionSettings& st,
                                     std::uint32_t seed) {
    Stage S;
    ReflectionLayers L;
    if (!stage_frame(S, master, source, region_in, st, seed, true)) {
        L.width = master.width(); L.height = master.height();
        L.base = master.buffer();
        L.region = S.region.empty() ? std::vector<float>(std::size_t(master.width()) * std::size_t(master.height()), 0.0f) : S.region;
        L.generated.assign(L.region.size(), 0.0f);
        L.readout.region_pct = S.region_pct;
        return L;
    }
    if (st.full_removal && S.top) {
        // Include the bright skirt of a clipped light. A tight fit to only
        // the white plateau leaves a coloured ring on phone and watch glass.
        Plane hot(S.W, S.H);
        for (std::size_t i = 0; i < S.N; ++i)
            hot.v[i] = S.M.v[i] * smoothstep(S.top[i], 0.94f, 0.995f);
        // A thin dial marking or a few isolated bright codes must not
        // seed a large hole. Expand only from a broad clipped plateau.
        const Plane density = gauss(hot, std::max(1.2f, 7.0f * S.sf));
        for (std::size_t i = 0; i < S.N; ++i)
            hot.v[i] *= smoothstep(density.v[i], 0.55f, 0.88f);
        const Plane nearby = max_filter(hot, std::max(2, int(std::lround(19.0f * S.sf))));
        const Plane floor = gauss(S.Y, std::max(1.0f, 3.0f * S.sf));
        for (std::size_t i = 0; i < S.N; ++i) {
            if (S.M.v[i] <= 0) continue;
            const float halo = nearby.v[i] * smoothstep(S.top[i], 0.65f, 0.92f);
            S.g.v[i] = std::max(S.g.v[i], halo);
            // Remove residual low-frequency veil without subtracting the
            // high-frequency contrast of the subject behind it.
            const float y = S.Y.v[i];
            const float edge = std::abs(y - floor.v[i]) / std::max(0.001f, floor.v[i]);
            const float strength = 0.45f * S.M.v[i] * (1.0f - smoothstep(edge, 0.10f, 0.45f));
            for (int c = 0; c < 3; ++c) {
                float& b = S.B[c].v[i];
                const float veil = std::max(0.0f, S.I[c].v[i] - b);
                b -= strength * std::min(std::max(0.0f, b), veil);
            }
        }
    }
    fill_frame(S, seed);
    if (st.full_removal) recover_previous(S, master, st, L);
    finish(S, master, L);
    return L;
}

SceneImage709 apply_reflection(const SceneImage709& master, const ReflectionLayers& L, float k) {
    if (k >= 1.0f || L.empty() || L.width != master.width() || L.height != master.height()) return master;
    SceneImage709 out = master;
    const float t = 1.0f - std::max(k, 0.0f);
    for (int c = 0; c < 3; ++c) {
        float* o = out.buffer().plane(c);
        const float* m = master.buffer().plane(c);
        const float* b = L.base.plane(c);
        for (std::size_t i = 0; i < master.buffer().plane_size(); ++i)
            if (L.region[i] > 0.0f) {
                const float v = m[i] - t * (m[i] - b[i]);
                o[i] = std::isfinite(v) ? v : m[i];   // 1.5 row 59: a value that is not finite keeps the master's
            }
    }
    return out;
}

SceneImage709 apply_glass(const SceneImage709& master, const ReflectionLayers& L, float ev, const ReflectionSettings& st, float k_user) {
    if (ev == 0.0f) return apply_reflection(master, L, k_user);
    SceneImage709 out = ev > 0.0f ? apply_reflection(master, L, k_user) : master;
    const float gain = std::exp2(ev);
    const std::size_t N = master.buffer().plane_size();
    for (int c = 0; c < 3; ++c) {
        float* o = out.buffer().plane(c);
        for (std::size_t i = 0; i < N; ++i) o[i] *= gain;
    }
    if (ev > 0.0f || L.empty() || L.width != master.width() || L.height != master.height()) return out;
    const int W = master.width(), H = master.height();
    const float sf = float(H) / 1080.0f;
    const float k = std::clamp(k_user, 0.0f, 1.0f) * std::exp2(st.glass_falloff * ev);
    // The lost core as a light: depth 0 at its edge, 1 along its spine (distance, normalised, smoothed).
    std::vector<std::uint8_t> outside(N);
    bool any = false;
    for (std::size_t i = 0; i < N; ++i) {
        outside[i] = L.generated[i] <= 0.5f;
        any |= !outside[i];
    }
    Plane depth(W, H);
    if (any) {
        Plane d = distance_to(outside, W, H);
        float dmax = 0.0f;
        for (std::size_t i = 0; i < N; ++i) {
            if (outside[i]) d.v[i] = 0.0f;
            dmax = std::max(dmax, d.v[i]);
        }
        for (float& v : d.v) v /= std::max(dmax, 1e-6f);
        d = gauss(d, 12.0f * sf);
        float m2 = 0.0f;
        for (float v : d.v) m2 = std::max(m2, v);
        Plane core(W, H);
        for (std::size_t i = 0; i < N; ++i) core.v[i] = outside[i] ? 0.0f : 1.0f;
        core = gauss(core, 2.0f * sf);
        for (std::size_t i = 0; i < N; ++i) {
            const float r = std::clamp(d.v[i] / std::max(m2, 1e-6f), 0.0f, 1.0f);
            depth.v[i] = r * r * (3 - 2 * r) * core.v[i];
        }
    }
    Rgb spec_s;
    for (int c = 0; c < 3; ++c) {
        Plane s(W, H);
        const float* m = master.buffer().plane(c);
        const float* b = L.base.plane(c);
        for (std::size_t i = 0; i < N; ++i) {
            const float d = m[i] - b[i];
            s.v[i] = std::isfinite(d) ? d : 0.0f;   // 1.5 row 59: a master's NaN is not blurred into its neighbours
        }
        spec_s[std::size_t(c)] = any ? gauss(s, 3.0f * sf) : s;
    }
    for (int c = 0; c < 3; ++c) {
        float* o = out.buffer().plane(c);
        const float* m = master.buffer().plane(c);
        const float* b = L.base.plane(c);
        for (std::size_t i = 0; i < N; ++i) {
            if (L.region[i] <= 0.0f) continue;
            const float spec = m[i] - b[i];
            const float dome = std::max(spec_s[std::size_t(c)].v[i], 0.0f) * std::exp2(st.rise_stops * depth.v[i]);
            const float w = std::clamp(L.generated[i], 0.0f, 1.0f);
            const float sg = spec + (1.0f - k) * w * (dome - spec);
            const float v = gain * (b[i] + k * sg);
            o[i] = std::isfinite(v) ? v : gain * m[i];   // 1.5 row 59: a value that is not finite keeps the master's
        }
    }
    return out;
}

// ---- Shot mode ---------------------------------------------------------------------------------------------------
namespace {

using Mat3 = std::array<double, 9>;
constexpr DialMotion kIdentityMotion{1, 0, 0, 0, 1, 0};
Mat3 to3(const DialMotion& a) { return {a[0], a[1], a[2], a[3], a[4], a[5], 0, 0, 1}; }
DialMotion to23(const Mat3& m) { return {m[0], m[1], m[2], m[3], m[4], m[5]}; }
Mat3 mul(const Mat3& A, const Mat3& B) {
    Mat3 C{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            for (int k = 0; k < 3; ++k) C[std::size_t(r * 3 + c)] += A[std::size_t(r * 3 + k)] * B[std::size_t(k * 3 + c)];
    return C;
}
Mat3 inv(const Mat3& m) {
    const double det = m[0] * m[4] - m[1] * m[3];
    const double a = m[4] / det, b = -m[1] / det, d = -m[3] / det, e = m[0] / det;
    return {a, b, -(a * m[2] + b * m[5]), d, e, -(d * m[2] + e * m[5]), 0, 0, 1};
}

bool sample(const Plane& p, double x, double y, float& v) {
    if (!(x >= 0.0 && y >= 0.0 && x <= double(p.w - 1) && y <= double(p.h - 1))) return false;
    const int x0 = int(x), y0 = int(y), x1 = std::min(x0 + 1, p.w - 1), y1 = std::min(y0 + 1, p.h - 1);
    const float tx = float(x - x0), ty = float(y - y0);
    v = (1 - ty) * ((1 - tx) * p.at(x0, y0) + tx * p.at(x1, y0)) + ty * ((1 - tx) * p.at(x0, y1) + tx * p.at(x1, y1));
    return true;
}

// Log luma at the working grid (block mean, ~540 rows) and where it may be tracked (away from the region).
struct TrackPlane {
    Plane L, valid;
    int f = 1;
};
TrackPlane track_plane(const SceneImage709& img, const std::vector<float>& exclude) {
    const int W = img.width(), H = img.height();
    TrackPlane t;
    t.f = std::max(1, int(std::lround(double(H) / kWorkRows)));
    const int f = t.f, w2 = W / f, h2 = H / f;
    t.L = Plane(w2, h2); t.valid = Plane(w2, h2);
    std::vector<std::uint8_t> excl(std::size_t(w2) * std::size_t(h2), 0);
    double mean = 0.0;
    for (int y = 0; y < h2; ++y)
        for (int x = 0; x < w2; ++x) {
            double s = 0.0; bool ex = false;
            for (int j = 0; j < f; ++j)
                for (int i = 0; i < f; ++i) {
                    const std::size_t k = std::size_t(y * f + j) * std::size_t(W) + std::size_t(x * f + i);
                    s += kLuma[0] * img.buffer().plane(0)[k] + kLuma[1] * img.buffer().plane(1)[k] + kLuma[2] * img.buffer().plane(2)[k];
                    if (!exclude.empty() && exclude[k] > 0.05f) ex = true;
                }
            t.L.at(x, y) = float(s / double(f * f));
            mean += s / double(f * f);
            excl[std::size_t(y) * std::size_t(w2) + std::size_t(x)] = ex;
        }
    mean /= double(std::max(1, w2 * h2));
    const float eps = float(1e-4 + 0.002 * mean);
    for (float& v : t.L.v) v = std::log2(std::max(v, 0.0f) + eps);
    // Weights: none on and right next to the region; then falling off with distance (a fifth of the frame
    // height), so the motion is the dial's next to the glass, not the case's or the background's (parallax).
    const Plane d = distance_to(excl, w2, h2);
    const float margin = 6.0f * float(h2) / float(kWorkRows), falloff = 0.2f * float(h2);
    bool any = false;
    for (std::uint8_t e : excl) any |= e != 0;
    for (std::size_t i = 0; i < d.v.size(); ++i)
        t.valid.v[i] = d.v[i] > margin ? (any ? std::exp(-(d.v[i] - margin) / falloff) : 1.0f) : 0.0f;
    return t;
}

Plane half_mean(const Plane& p) {
    Plane o(std::max(1, p.w / 2), std::max(1, p.h / 2));
    for (int y = 0; y < o.h; ++y)
        for (int x = 0; x < o.w; ++x)
            o.at(x, y) = 0.25f * (p.at(2 * x, 2 * y) + p.at(std::min(2 * x + 1, p.w - 1), 2 * y) + p.at(2 * x, std::min(2 * y + 1, p.h - 1)) +
                                  p.at(std::min(2 * x + 1, p.w - 1), std::min(2 * y + 1, p.h - 1)));
    return o;
}

bool solve4(double H[16], double g[4], double x[4]) {
    double A[4][5];
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) A[r][c] = H[r * 4 + c];
        A[r][4] = -g[r];
    }
    for (int c = 0; c < 4; ++c) {
        int piv = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::fabs(A[r][c]) > std::fabs(A[piv][c])) piv = r;
        if (std::fabs(A[piv][c]) < 1e-12) return false;
        for (int k = 0; k < 5; ++k) std::swap(A[c][k], A[piv][k]);
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double m = A[r][c] / A[c][c];
            for (int k = c; k < 5; ++k) A[r][k] -= m * A[c][k];
        }
    }
    for (int r = 0; r < 4; ++r) x[r] = A[r][4] / A[r][r];
    return true;
}

// Robust (Tukey) Gauss-Newton fit of a similarity about the plane's centre, coarse to fine.
// Returns the affine from A0's pixel coordinates to A1's, at the working grid.
DialMotion fit_similarity(const TrackPlane& T0, const TrackPlane& T1) {
    std::vector<Plane> A0{T0.L}, A1{T1.L}, V;
    Plane v0 = T0.valid;
    for (std::size_t i = 0; i < v0.v.size(); ++i) v0.v[i] *= T1.valid.v[i];
    V.push_back(v0);
    while (A0.back().w >= 80 && A0.back().h >= 48) {
        A0.push_back(half_mean(A0.back())); A1.push_back(half_mean(A1.back()));
        const Plane& vb = V.back();
        Plane vv = half_mean(vb);
        for (int y = 0; y < vv.h; ++y)   // a coarse cell touching the excluded area is excluded
            for (int x = 0; x < vv.w; ++x) {
                const float m = std::min({vb.at(2 * x, 2 * y), vb.at(std::min(2 * x + 1, vb.w - 1), 2 * y), vb.at(2 * x, std::min(2 * y + 1, vb.h - 1)),
                                          vb.at(std::min(2 * x + 1, vb.w - 1), std::min(2 * y + 1, vb.h - 1))});
                if (m <= 0.0f) vv.at(x, y) = 0.0f;
            }
        V.push_back(vv);
    }
    double p[4] = {0, 0, 0, 0};   // a, b, tx, ty
    for (int lv = int(A0.size()) - 1; lv >= 0; --lv) {
        if (lv != int(A0.size()) - 1) { p[2] *= 2.0; p[3] *= 2.0; }
        const Plane& a0 = A0[std::size_t(lv)];
        const Plane& a1 = A1[std::size_t(lv)];
        const Plane& va = V[std::size_t(lv)];
        Plane gx(a1.w, a1.h), gy(a1.w, a1.h);
        for (int y = 0; y < a1.h; ++y)
            for (int x = 0; x < a1.w; ++x) {
                gx.at(x, y) = 0.5f * (a1.at(std::min(x + 1, a1.w - 1), y) - a1.at(std::max(x - 1, 0), y));
                gy.at(x, y) = 0.5f * (a1.at(x, std::min(y + 1, a1.h - 1)) - a1.at(x, std::max(y - 1, 0)));
            }
        const double cx = 0.5 * (a0.w - 1), cy = 0.5 * (a0.h - 1);
        const int stride = std::max(1, int(std::sqrt(double(a0.w) * a0.h / 60000.0)));
        for (int it = 0; it < 20; ++it) {
            std::vector<float> res;
            auto warp = [&](int x, int y, double& xp, double& yp) {
                const double X = x - cx, Y = y - cy;
                xp = (1 + p[0]) * X - p[1] * Y + cx + p[2];
                yp = p[1] * X + (1 + p[0]) * Y + cy + p[3];
            };
            for (int y = 1; y < a0.h - 1; y += stride)
                for (int x = 1; x < a0.w - 1; x += stride) {
                    if (va.at(x, y) < 0.1f) continue;
                    double xp, yp; float i1;
                    warp(x, y, xp, yp);
                    if (sample(a1, xp, yp, i1)) res.push_back(std::fabs(i1 - a0.at(x, y)));
                }
            if (res.size() < 200) return kIdentityMotion;
            const double sigma = std::max(1e-3, 1.4826 * double(percentile(res, 0.5)));
            const double c = 4.685 * sigma;
            double Hm[16] = {0}, g[4] = {0};
            for (int y = 1; y < a0.h - 1; y += stride)
                for (int x = 1; x < a0.w - 1; x += stride) {
                    const float wv = va.at(x, y);
                    if (wv <= 0.0f) continue;
                    double xp, yp; float i1, ix, iy;
                    warp(x, y, xp, yp);
                    if (!sample(a1, xp, yp, i1) || !sample(gx, xp, yp, ix) || !sample(gy, xp, yp, iy)) continue;
                    const double r = double(i1) - a0.at(x, y), u = r / c;
                    if (std::fabs(u) >= 1.0) continue;
                    const double w = wv * (1 - u * u) * (1 - u * u);
                    const double X = x - cx, Y = y - cy;
                    const double J[4] = {ix * X + iy * Y, -ix * Y + iy * X, ix, iy};
                    for (int i = 0; i < 4; ++i) {
                        g[i] += w * J[i] * r;
                        for (int k = 0; k < 4; ++k) Hm[i * 4 + k] += w * J[i] * J[k];
                    }
                }
            for (int i = 0; i < 4; ++i) Hm[i * 5] *= 1.0 + 1e-6;
            double d[4];
            if (!solve4(Hm, g, d)) break;
            for (int i = 0; i < 4; ++i) p[i] += d[i];
            if (std::fabs(d[2]) < 1e-3 && std::fabs(d[3]) < 1e-3 && std::fabs(d[0]) < 1e-6 && std::fabs(d[1]) < 1e-6) break;
        }
    }
    const Plane& a0 = A0.front();
    const double cx = 0.5 * (a0.w - 1), cy = 0.5 * (a0.h - 1);
    return {1 + p[0], -p[1], cx + p[2] - (1 + p[0]) * cx + p[1] * cy, p[1], 1 + p[0], cy + p[3] - p[1] * cx - (1 + p[0]) * cy};
}

DialMotion to_full(const DialMotion& work, int f) {
    const double o = 0.5 * (f - 1);
    const Mat3 S{double(f), 0, o, 0, double(f), o, 0, 0, 1};   // working -> full
    return to23(mul(mul(S, to3(work)), inv(S)));
}

// What Shot mode keeps of a frame between passes: the region's box (padded for the dial's travel) of Base with the
// veil off (no fill, no grain), the lost weight and the codes.
struct Tile {
    bool active = false;
    Box box;                 // full-frame coordinates
    Rgb B;
    Plane gd, top, M, clear;   // clear: (1 - veil fraction)^2, how well this frame saw the dial there
    float ref = 1.0f;
    bool at(double x, double y, float b[3], float& gdv) const {
        const double u = x - box.x0, v = y - box.y0;
        float t;
        if (!sample(gd, u, v, t)) return false;
        gdv = t;
        for (int c = 0; c < 3; ++c) sample(B[std::size_t(c)], u, v, b[c]);
        return true;
    }
    float clear_at(double x, double y) const {
        float q = 0.0f;
        sample(clear, x - box.x0, y - box.y0, q);
        return q;
    }
};
struct HoleOut {
    bool active = false;
    Box box;
    Rgb U;      // what the lost pixels take: borrowed (R) or generated (1 - R)
    Plane R;
    float grain_codes = 0.35f;
};
Plane crop_full(const std::vector<float>& v, int W, const Box& b) {
    Plane o(b.x1 - b.x0, b.y1 - b.y0);
    for (int y = b.y0; y < b.y1; ++y)
        for (int x = b.x0; x < b.x1; ++x) o.at(x - b.x0, y - b.y0) = v[std::size_t(y) * std::size_t(W) + std::size_t(x)];
    return o;
}
// Base of frame j at full-frame (x, y): the veil-free Base where the codes held, the borrowed / generated value where not.
bool compose(const Tile& T, const HoleOut& Ho, double x, double y, float out[3]) {
    float b[3], gdv;
    if (!T.active || !T.at(x, y, b, gdv)) return false;
    float u[3];
    const double hx = x - Ho.box.x0, hy = y - Ho.box.y0;
    if (Ho.active && gdv > 0.0f && sample(Ho.U[0], hx, hy, u[0])) {
        sample(Ho.U[1], hx, hy, u[1]); sample(Ho.U[2], hx, hy, u[2]);
        for (int c = 0; c < 3; ++c) out[c] = (1 - gdv) * b[c] + gdv * u[c];
    } else {
        for (int c = 0; c < 3; ++c) out[c] = b[c];
    }
    return true;
}

}  // namespace

DialMotion estimate_dial_motion(const SceneImage709& from, const SceneImage709& to, const std::vector<float>& exclude) {
    if (from.width() != to.width() || from.height() != to.height() || from.width() < 16 || from.height() < 16) return kIdentityMotion;
    const TrackPlane a = track_plane(from, exclude), b = track_plane(to, exclude);
    return to_full(fit_similarity(a, b), a.f);
}

ReflectionShotReport separate_reflection_shot(int frames, const std::function<ReflectionShotFrame(int)>& frame,
                                              const ReflectionSource& codes, const ReflectionSettings& st, std::uint32_t seed,
                                              const std::function<void(int, ReflectionLayers&&)>& out) {
    ReflectionShotReport rep;
    if (frames <= 0) return rep;
    std::vector<Tile> tiles(static_cast<std::size_t>(frames));
    std::vector<TrackPlane> track(static_cast<std::size_t>(frames));
    int W = 0, H = 0;
    float sf = 1.0f, grain_sigma = 0.6f;
    CodeCurve cc{codes.curve, codes.own_codes && reads_video_codes(codes.curve), std::clamp(codes.bits, 1, 16)};
    // Pass 1: every frame's veil-free Base, lost weight and tracking plane.
    for (int j = 0; j < frames; ++j) {
        ReflectionShotFrame fr = frame(j);
        W = fr.master.width(); H = fr.master.height();
        ReflectionSource src = codes;
        src.top = fr.top.size() == std::size_t(W) * std::size_t(H) ? fr.top.data() : nullptr;
        track[std::size_t(j)] = track_plane(fr.master, fr.region);
        Stage S;
        if (!stage_frame(S, fr.master, src, fr.region, st, seed + std::uint32_t(j), false)) continue;
        sf = S.sf; grain_sigma = S.grain_sigma;
        Tile& T = tiles[std::size_t(j)];
        T.active = true;
        T.box = bbox(S.M, 0.0f, int(std::ceil(64.0f * sf)));
        T.ref = S.ref;
        T.gd = crop(lost_weight(S), T.box);
        T.M = crop(S.M, T.box);
        for (int c = 0; c < 3; ++c) T.B[std::size_t(c)] = crop(S.B[std::size_t(c)], T.box);
        T.top = src.top ? crop_full(fr.top, W, T.box) : Plane(T.box.x1 - T.box.x0, T.box.y1 - T.box.y0, 0.5f);
        {   // how clear of the veil each pixel was in this frame: a spot under 90 % veil is a poor witness
            Plane by(W, H), iy(W, H);
            for (std::size_t i = 0; i < S.N; ++i)
                for (int c = 0; c < 3; ++c) { by.v[i] += kLuma[c] * S.B[std::size_t(c)].v[i]; iy.v[i] += kLuma[c] * S.I[std::size_t(c)].v[i]; }
            const Plane byc = crop(by, T.box), iyc = gauss(crop(iy, T.box), 1.5f * sf);
            T.clear = Plane(byc.w, byc.h);
            for (std::size_t i = 0; i < byc.v.size(); ++i) {
                const float f = 1.0f - std::clamp(byc.v[i] / std::max(iyc.v[i], 1e-6f), 0.0f, 1.0f);
                const float q = std::max(1.0f - f, 0.02f);
                T.clear.v[i] = q * q;
            }
        }
    }
    // Pass 2: the dial's motion, frame to frame, then frame t -> frame j for every pair.
    rep.dial_steps.assign(std::size_t(frames), kIdentityMotion);
    std::vector<Mat3> cum(std::size_t(frames), to3(kIdentityMotion));
    for (int j = 1; j < frames; ++j) {
        rep.dial_steps[std::size_t(j)] = to_full(fit_similarity(track[std::size_t(j - 1)], track[std::size_t(j)]), track[std::size_t(j)].f);
        cum[std::size_t(j)] = mul(to3(rep.dial_steps[std::size_t(j)]), cum[std::size_t(j - 1)]);
    }
    track.clear(); track.shrink_to_fit();
    auto t_to_j = [&](int t, int j) { return mul(cum[std::size_t(j)], inv(cum[std::size_t(t)])); };
    const StepTables tables(cc);
    const float qmax = float((1u << cc.bits) - 1u);
    // Pass 3: lost pixels: borrowed from the frames that saw them, else one continuation of the all-frame mean.
    std::vector<HoleOut> holes(static_cast<std::size_t>(frames));
    for (int t = 0; t < frames; ++t) {
        const Tile& Tt = tiles[std::size_t(t)];
        if (!Tt.active) continue;
        Box hb = bbox(Tt.gd, 0.01f, int(std::ceil(40.0f * sf)));
        if (hb.empty()) continue;
        hb = {hb.x0 + Tt.box.x0, hb.y0 + Tt.box.y0, hb.x1 + Tt.box.x0, hb.y1 + Tt.box.y0};   // full-frame coordinates
        const int cw = hb.x1 - hb.x0, chh = hb.y1 - hb.y0;
        HoleOut& Ho = holes[std::size_t(t)];
        Ho.active = true; Ho.box = hb;
        Rgb mean, breal;
        Plane seen(cw, chh), den(cw, chh), qden(cw, chh), wseen(cw, chh);
        for (int c = 0; c < 3; ++c) { mean[std::size_t(c)] = Plane(cw, chh); breal[std::size_t(c)] = Plane(cw, chh); }
        Plane msum(cw, chh);
        double wsum_t = 0.0;
        for (int j = 0; j < frames; ++j)
            if (j != t) wsum_t += std::exp(-std::fabs(double(j - t)) / 6.0);
        for (int j = 0; j < frames; ++j) {
            const Tile& Tj = tiles[std::size_t(j)];
            if (!Tj.active) continue;
            const Mat3 A = t_to_j(t, j);
            const float wt = j == t ? 0.0f : float(std::exp(-std::fabs(double(j - t)) / 6.0));
            rows(chh, [&](int y0, int y1) {
                for (int yy = y0; yy < y1; ++yy)
                    for (int xx = 0; xx < cw; ++xx) {
                        const double x = xx + hb.x0, y = yy + hb.y0;
                        const double xj = A[0] * x + A[1] * y + A[2], yj = A[3] * x + A[4] * y + A[5];
                        float b[3], gdv;
                        if (!Tj.at(xj, yj, b, gdv)) continue;
                        const float c = 1.0f - gdv, conf = c * c * c * c, q = Tj.clear_at(xj, yj);
                        seen.at(xx, yy) = std::max(seen.at(xx, yy), conf);
                        msum.at(xx, yy) += conf * q;
                        den.at(xx, yy) += wt * conf * q;
                        qden.at(xx, yy) += wt * conf;
                        for (int k = 0; k < 3; ++k) {
                            mean[std::size_t(k)].at(xx, yy) += conf * q * b[k];
                            breal[std::size_t(k)].at(xx, yy) += wt * conf * q * b[k];
                        }
                    }
            });
        }
        for (std::size_t i = 0; i < seen.v.size(); ++i) wseen.v[i] = std::clamp((seen.v[i] - 0.5f) * 4.0f, 0.0f, 1.0f);
        Rgb fill;
        for (int c = 0; c < 3; ++c) {
            Plane lv(cw, chh);
            double sv = 0.0, sw = 0.0;
            for (std::size_t i = 0; i < lv.v.size(); ++i) {
                lv.v[i] = std::log2(std::max(mean[std::size_t(c)].v[i] / std::max(msum.v[i], 1e-6f), 1e-4f));
                sv += double(lv.v[i]) * wseen.v[i]; sw += wseen.v[i];
            }
            fill[std::size_t(c)] = push_pull(lv, wseen, sw > 0.0 ? float(sv / sw) : std::log2(1e-4f));
        }
        Plane R(cw, chh);
        for (std::size_t i = 0; i < R.v.size(); ++i)
            R.v[i] = seen.v[i] >= 0.5f ? std::clamp(float(den.v[i] / std::max(wsum_t * 0.05, 1e-9)), 0.0f, 1.0f) : 0.0f;
        (void)qden;
        R = gauss(R, 2.0f * sf);
        // grain of the clean dial beside the lost area (this frame's own codes)
        {
            std::vector<float> dev;
            Plane tc(cw, chh), self(cw, chh);
            for (int yy = 0; yy < chh; ++yy)
                for (int xx = 0; xx < cw; ++xx) {
                    const int x = xx + hb.x0 - Tt.box.x0, y = yy + hb.y0 - Tt.box.y0;
                    tc.at(xx, yy) = Tt.top.at(x, y);
                    const float c = 1.0f - Tt.gd.at(x, y);
                    self.at(xx, yy) = c * c * c * c;
                }
            const Plane tl = gauss(tc, 1.5f * sf);
            for (std::size_t i = 0; i < tc.v.size(); ++i)
                if (self.v[i] > 0.99f) dev.push_back(std::fabs(tc.v[i] - tl.v[i]) * qmax);
            Ho.grain_codes = dev.size() > 200 ? 1.4826f * percentile(dev, 0.5) : 0.35f * qmax / 255.0f;
        }
        const Plane n = grain(cw, chh, seed + std::uint32_t(t), 2u, grain_sigma);
        for (int c = 0; c < 3; ++c) Ho.U[std::size_t(c)] = Plane(cw, chh);
        for (std::size_t i = 0; i < R.v.size(); ++i) {
            float f3[3], fy = 0.0f;
            for (int c = 0; c < 3; ++c) fy += kLuma[c] * (f3[c] = std::exp2(fill[std::size_t(c)].v[i]));
            const float gy = std::max(fy + tables.step_at_scene(fy) * Ho.grain_codes * n.v[i], 0.0f);
            for (int c = 0; c < 3; ++c) {
                const float gen = fy > 1e-6f ? f3[c] * gy / fy : gy;
                const float br = den.v[i] > 1e-9f ? breal[std::size_t(c)].v[i] / den.v[i] : gen;
                Ho.U[std::size_t(c)].v[i] = R.v[i] * br + (1 - R.v[i]) * gen;
            }
        }
        Ho.R = std::move(R);
    }
    // Pass 4: motion-compensated temporal filter of Base over +-4 frames, grain, write.
    double borrowed_sum = 0.0, generated_sum = 0.0;
    int counted = 0;
    for (int t = 0; t < frames; ++t) {
        ReflectionShotFrame fr = frame(t);
        ReflectionLayers L;
        L.width = W; L.height = H;
        L.base = fr.master.buffer();
        const std::size_t N = std::size_t(W) * std::size_t(H);
        L.region.assign(N, 0.0f);
        L.generated.assign(N, 0.0f);
        for (std::size_t i = 0; i < N && i < fr.region.size(); ++i) L.region[i] = std::clamp(fr.region[i], 0.0f, 1.0f);
        const Tile& Tt = tiles[std::size_t(t)];
        std::size_t inside = 0;
        for (float r : L.region) inside += r > 0.5f;
        L.readout.region_pct = 100.0 * double(inside) / double(N);
        if (!Tt.active) { out(t, std::move(L)); continue; }
        const HoleOut& Ht = holes[std::size_t(t)];
        const Box tb = Tt.box;
        const int cw = tb.x1 - tb.x0, chh = tb.y1 - tb.y0;
        Rgb Bt, I, acc;
        Plane wacc(cw, chh), G(cw, chh), Bo(cw, chh);
        for (int c = 0; c < 3; ++c) {
            Bt[std::size_t(c)] = Plane(cw, chh); acc[std::size_t(c)] = Plane(cw, chh);
            I[std::size_t(c)] = crop_full(std::vector<float>(fr.master.buffer().plane(c), fr.master.buffer().plane(c) + N), W, tb);
        }
        for (int yy = 0; yy < chh; ++yy)
            for (int xx = 0; xx < cw; ++xx) {
                float b[3];
                compose(Tt, Ht, xx + tb.x0, yy + tb.y0, b);
                for (int c = 0; c < 3; ++c) Bt[std::size_t(c)].at(xx, yy) = b[c];
                float r = 0.0f;
                if (Ht.active) sample(Ht.R, double(xx + tb.x0 - Ht.box.x0), double(yy + tb.y0 - Ht.box.y0), r);
                const float gdv = Tt.gd.at(xx, yy);
                G.at(xx, yy) = gdv * (1 - r);
                Bo.at(xx, yy) = gdv * r;
            }
        for (int k = -4; k <= 4; ++k) {
            const int j = t + k;
            if (j < 0 || j >= frames || !tiles[std::size_t(j)].active) continue;
            const Mat3 A = t_to_j(t, j);
            Rgb Bj, diff;
            Plane ok(cw, chh);
            for (int c = 0; c < 3; ++c) { Bj[std::size_t(c)] = Plane(cw, chh); diff[std::size_t(c)] = Plane(cw, chh); }
            rows(chh, [&](int y0, int y1) {
                for (int yy = y0; yy < y1; ++yy)
                    for (int xx = 0; xx < cw; ++xx) {
                        const double x = xx + tb.x0, y = yy + tb.y0;
                        float b[3];
                        if (!compose(tiles[std::size_t(j)], holes[std::size_t(j)], A[0] * x + A[1] * y + A[2], A[3] * x + A[4] * y + A[5], b)) continue;
                        ok.at(xx, yy) = 1.0f;
                        for (int c = 0; c < 3; ++c) {
                            Bj[std::size_t(c)].at(xx, yy) = b[c];
                            diff[std::size_t(c)].at(xx, yy) = b[c] - Bt[std::size_t(c)].at(xx, yy);
                        }
                    }
            });
            for (int c = 0; c < 3; ++c) diff[std::size_t(c)] = gauss(diff[std::size_t(c)], 1.5f * sf);
            const float wk = std::exp(-0.5f * float(k * k) / 4.0f);
            const float noise_floor = 0.002f / kRefPeak * Tt.ref;
            for (int yy = 0; yy < chh; ++yy)
                for (int xx = 0; xx < cw; ++xx) {
                    if (ok.at(xx, yy) < 0.5f) continue;
                    float dev = 0.0f;
                    for (int c = 0; c < 3; ++c) dev = std::max(dev, std::fabs(diff[std::size_t(c)].at(xx, yy)));
                    const float noise = 1.5f * tables.step(Tt.top.at(xx, yy)) + noise_floor;
                    const float w = wk * std::exp(-0.5f * (dev / noise) * (dev / noise));
                    wacc.at(xx, yy) += w;
                    for (int c = 0; c < 3; ++c) acc[std::size_t(c)].at(xx, yy) += w * Bj[std::size_t(c)].at(xx, yy);
                }
        }
        Rgb Ilp;
        for (int c = 0; c < 3; ++c) Ilp[std::size_t(c)] = gauss(I[std::size_t(c)], 1.5f * sf);
        const Plane n = grain(cw, chh, seed + std::uint32_t(t), 3u, grain_sigma);
        const float gcodes = Ht.active ? Ht.grain_codes : 0.35f * qmax / 255.0f;
        std::size_t gen = 0, bor = 0, refl = 0;
        for (int yy = 0; yy < chh; ++yy)
            for (int xx = 0; xx < cw; ++xx) {
                const float m = Tt.M.at(xx, yy);
                if (m <= 0.0f) continue;
                const std::size_t i = std::size_t(yy + tb.y0) * std::size_t(W) + std::size_t(xx + tb.x0);
                float bt[3], btf[3], iy = 0.0f, by = 0.0f, ily = 0.0f, fy = 0.0f;
                for (int c = 0; c < 3; ++c) {
                    bt[c] = Bt[std::size_t(c)].at(xx, yy);
                    btf[c] = wacc.at(xx, yy) > 0.0f ? acc[std::size_t(c)].at(xx, yy) / wacc.at(xx, yy) : bt[c];
                    iy += kLuma[c] * I[std::size_t(c)].at(xx, yy); by += kLuma[c] * bt[c];
                    ily += kLuma[c] * Ilp[std::size_t(c)].at(xx, yy); fy += kLuma[c] * btf[c];
                }
                const float a = std::max(smoothstep((iy - by) / std::max(ily, 1e-4f), 0.2f, 0.7f), G.at(xx, yy));
                const float gy = std::max(fy + tables.step_at_scene(fy) * gcodes * n.at(xx, yy), 0.0f);
                float oy = 0.0f;
                for (int c = 0; c < 3; ++c) {
                    const float ratio = fy > 1e-5f ? std::clamp(btf[c] / fy, 0.0f, 4.0f) : 1.0f;
                    const float v = std::max(std::min((1 - a) * bt[c] + a * gy * ratio, I[std::size_t(c)].at(xx, yy)), 0.0f);
                    L.base.plane(c)[i] = v;
                    oy += kLuma[c] * v;
                }
                L.generated[i] = G.at(xx, yy);
                if (L.region[i] > 0.5f) {
                    gen += G.at(xx, yy) > 0.5f;
                    bor += Bo.at(xx, yy) > 0.5f;
                    refl += (iy - oy) >= 0.5f * iy && iy > 0.0f;
                }
            }
        if (inside > 0) {
            L.readout.generated_pct = 100.0 * double(gen) / double(inside);
            L.readout.borrowed_pct = 100.0 * double(bor) / double(inside);
            L.readout.recovered_pct = 100.0 - L.readout.generated_pct - L.readout.borrowed_pct;
            L.readout.reflection_pct = 100.0 * double(refl) / double(inside);
            borrowed_sum += L.readout.borrowed_pct; generated_sum += L.readout.generated_pct; ++counted;
        }
        out(t, std::move(L));
    }
    if (counted) { rep.borrowed_pct = borrowed_sum / counted; rep.generated_pct = generated_sum / counted; }
    return rep;
}

// ---- A drawn window (1.5, 5 Dec 2026) --------------------------------------------------------------------------

std::string reflection_window_error(const ReflectionWindow& win) {
    const float v[] = {win.cx, win.cy, win.w, win.h, win.angle_deg, win.feather};
    for (float x : v)
        if (!std::isfinite(x)) return "the reflection window's values must be finite";
    if (!(win.w > 0.0f && win.w <= 2.0f && win.h > 0.0f && win.h <= 2.0f)) return "the reflection window's size must be in (0, 2]";
    if (win.cx < -0.5f || win.cx > 1.5f || win.cy < -0.5f || win.cy > 1.5f) return "the reflection window's centre must be in [-0.5, 1.5]";
    if (win.feather < -0.5f || win.feather > 0.5f) return "the reflection window's feather must be in [-0.5, 0.5]";
    if (win.free) {
        if (win.points.size() < 3) return "a free reflection window needs 3 or more points";
        for (const auto& p : win.points)
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || std::abs(p[0]) > 2.0f || std::abs(p[1]) > 2.0f)
                return "a free reflection window's points must be finite and within [-2, 2]";
    }
    return {};
}

namespace {
constexpr double kPi = 3.14159265358979323846;

// The soft edge at signed distance d (pixels, inside < 0) for a feather of f pixels: f > 0 fades outward (1 at the
// edge and inside, 0 at f outside), f < 0 inward (0 at the edge, 1 at |f| inside), 0: hard. Smoothstepped.
float edge_weight(double d, double f) {
    double t;
    if (f > 1e-9) t = std::clamp(1.0 - d / f, 0.0, 1.0);
    else if (f < -1e-9) t = std::clamp(-d / -f, 0.0, 1.0);
    else return d <= 0.0 ? 1.0f : 0.0f;
    return float(t * t * (3.0 - 2.0 * t));
}

// A free point (window frame) to frame pixels.
std::array<double, 2> to_px(const ReflectionWindow& win, const std::array<float, 2>& p, double W, double H) {
    const double a = double(win.angle_deg) * kPi / 180.0, ca = std::cos(a), sa = std::sin(a);
    const double u = double(p[0]) * double(win.w) * W, v = double(p[1]) * double(win.h) * H;
    return {double(win.cx) * W + ca * u - sa * v, double(win.cy) * H + sa * u + ca * v};
}

// 1-D squared distance transform (Felzenszwalb and Huttenlocher): d[q] = min_p (q - p)^2 + f[p]. Empty cells hold
// kFar (finite, so the parabola maths stays finite); a line with no site comes out at kFar or more.
constexpr double kFar = 1e20;
void dt1d(const double* f, int n, double* d, int* v, double* z) {
    int k = 0;
    v[0] = 0;
    z[0] = -1e30, z[1] = 1e30;
    for (int q = 1; q < n; ++q) {
        double s = ((f[q] + double(q) * q) - (f[v[k]] + double(v[k]) * v[k])) / (2.0 * q - 2.0 * v[k]);
        while (s <= z[k]) {
            --k;
            s = ((f[q] + double(q) * q) - (f[v[k]] + double(v[k]) * v[k])) / (2.0 * q - 2.0 * v[k]);
        }
        ++k;
        v[k] = q;
        z[k] = s, z[k + 1] = 1e30;
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < q) ++k;
        d[q] = (double(q) - v[k]) * (double(q) - v[k]) + f[v[k]];
    }
}

// Euclidean distance (pixels) from each pixel to the nearest pixel where `site` is true; huge where there is none.
std::vector<double> edt_distance(const std::vector<std::uint8_t>& site, int W, int H) {
    std::vector<double> g(std::size_t(W) * H);
    for (std::size_t i = 0; i < g.size(); ++i) g[i] = site[i] ? 0.0 : kFar;
    const int n = std::max(W, H);
    std::vector<double> f(n), d(n), z(n + 1);
    std::vector<int> v(n);
    for (int x = 0; x < W; ++x) {
        for (int y = 0; y < H; ++y) f[y] = g[std::size_t(y) * W + x];
        dt1d(f.data(), H, d.data(), v.data(), z.data());
        for (int y = 0; y < H; ++y) g[std::size_t(y) * W + x] = d[y];
    }
    for (int y = 0; y < H; ++y) {
        double* row = g.data() + std::size_t(y) * W;
        for (int x = 0; x < W; ++x) f[x] = row[x];
        dt1d(f.data(), W, d.data(), v.data(), z.data());
        for (int x = 0; x < W; ++x) row[x] = d[x] >= kFar * 0.5 ? 1e300 : std::sqrt(d[x]);
    }
    return g;
}

// Which pixel centres the closed polygon holds (even-odd), row by row.
std::vector<std::uint8_t> fill_polygon(const std::vector<std::array<double, 2>>& poly, int W, int H) {
    std::vector<std::uint8_t> in(std::size_t(W) * H, 0);
    const std::size_t n = poly.size();
    std::vector<double> xs;
    for (int y = 0; y < H; ++y) {
        const double py = y + 0.5;
        xs.clear();
        for (std::size_t i = 0; i < n; ++i) {
            const auto& a = poly[i];
            const auto& b = poly[(i + 1) % n];
            if ((a[1] <= py && b[1] > py) || (b[1] <= py && a[1] > py))
                xs.push_back(a[0] + (py - a[1]) / (b[1] - a[1]) * (b[0] - a[0]));
        }
        std::sort(xs.begin(), xs.end());
        for (std::size_t k = 0; k + 1 < xs.size(); k += 2) {
            const int x0 = std::max(0, int(std::ceil(xs[k] - 0.5))), x1 = std::min(W - 1, int(std::floor(xs[k + 1] - 0.5)));
            for (int x = x0; x <= x1; ++x) in[std::size_t(y) * W + x] = 1;
        }
    }
    return in;
}
}  // namespace

std::array<double, 2> reflection_point_px(const ReflectionWindow& win, std::size_t i, int width, int height) {
    if (i >= win.points.size()) return {0.0, 0.0};
    return to_px(win, win.points[i], width, height);
}

void reflection_set_point_px(ReflectionWindow& win, std::size_t i, double x, double y, int width, int height) {
    if (i >= win.points.size() || width <= 0 || height <= 0) return;
    const double W = width, H = height;
    const double a = double(win.angle_deg) * kPi / 180.0, ca = std::cos(a), sa = std::sin(a);
    const double dx = x - double(win.cx) * W, dy = y - double(win.cy) * H;
    const double u = ca * dx + sa * dy, v = -sa * dx + ca * dy;
    win.points[i] = {float(u / (double(win.w) * W)), float(v / (double(win.h) * H))};
}

std::vector<std::array<double, 2>> reflection_window_outline(const ReflectionWindow& win, int width, int height) {
    std::vector<std::array<double, 2>> out;
    if (width <= 0 || height <= 0) return out;
    const double W = width, H = height;
    if (win.free) {
        const std::size_t n = win.points.size();
        if (n < 3) return out;
        std::vector<std::array<double, 2>> p(n);
        for (std::size_t i = 0; i < n; ++i) p[i] = to_px(win, win.points[i], W, H);
        if (!win.smooth) return p;
        constexpr int kSteps = 16;   // per span of the closed Catmull-Rom curve
        out.reserve(n * kSteps);
        for (std::size_t i = 0; i < n; ++i) {
            const auto& p0 = p[(i + n - 1) % n];
            const auto& p1 = p[i];
            const auto& p2 = p[(i + 1) % n];
            const auto& p3 = p[(i + 2) % n];
            for (int s = 0; s < kSteps; ++s) {
                const double t = double(s) / kSteps, t2 = t * t, t3 = t2 * t;
                std::array<double, 2> q;
                for (int c = 0; c < 2; ++c)
                    q[c] = 0.5 * ((2.0 * p1[c]) + (-p0[c] + p2[c]) * t + (2.0 * p0[c] - 5.0 * p1[c] + 4.0 * p2[c] - p3[c]) * t2 +
                                  (-p0[c] + 3.0 * p1[c] - 3.0 * p2[c] + p3[c]) * t3);
                out.push_back(q);
            }
        }
        return out;
    }
    const double hx = 0.5 * double(win.w) * W, hy = 0.5 * double(win.h) * H;
    std::vector<std::array<float, 2>> local;
    if (win.ellipse) {
        constexpr int kSteps = 96;
        for (int s = 0; s < kSteps; ++s) {
            const double a = 2.0 * kPi * s / kSteps;
            local.push_back({float(0.5 * std::cos(a)), float(0.5 * std::sin(a))});
        }
    } else {
        local = {{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}};
    }
    (void)hx, (void)hy;
    for (const auto& q : local) out.push_back(to_px(win, q, W, H));
    return out;
}

ReflectionWindow reflection_free_window(const std::vector<std::array<double, 2>>& px, int width, int height,
                                        const ReflectionWindow& like) {
    if (px.size() < 3 || width <= 0 || height <= 0) return like;
    double x0 = px[0][0], x1 = x0, y0 = px[0][1], y1 = y0;
    for (const auto& p : px) x0 = std::min(x0, p[0]), x1 = std::max(x1, p[0]), y0 = std::min(y0, p[1]), y1 = std::max(y1, p[1]);
    const double W = width, H = height;
    ReflectionWindow w = like;
    w.free = true;
    w.ellipse = false;   // a free shape is never an ellipse, as the project and master readers set it
    w.angle_deg = 0.0f;
    w.cx = float(std::clamp((x0 + x1) / 2.0 / W, -0.5, 1.5)), w.cy = float(std::clamp((y0 + y1) / 2.0 / H, -0.5, 1.5));
    w.w = float(std::clamp((x1 - x0) / W, 0.005, 2.0)), w.h = float(std::clamp((y1 - y0) / H, 0.005, 2.0));
    w.points.clear();
    for (const auto& p : px)
        w.points.push_back({float(std::clamp((p[0] - double(w.cx) * W) / (double(w.w) * W), -2.0, 2.0)),
                            float(std::clamp((p[1] - double(w.cy) * H) / (double(w.h) * H), -2.0, 2.0))});
    return w;
}

std::vector<std::array<float, 2>> reflection_points_like(const ReflectionWindow& win) {
    if (win.free && win.points.size() >= 3) return win.points;
    if (!win.ellipse) return {{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}};
    std::vector<std::array<float, 2>> p;
    for (int s = 0; s < 8; ++s) {
        const double a = 2.0 * kPi * s / 8.0;
        p.push_back({float(0.5 * std::cos(a)), float(0.5 * std::sin(a))});
    }
    return p;
}

std::vector<std::array<double, 2>> reflection_simplify(const std::vector<std::array<double, 2>>& line, double tolerance) {
    const std::size_t n = line.size();
    if (n < 4 || !(tolerance > 0.0)) return line;
    std::vector<char> keep(n, 0);
    keep[0] = keep[n - 1] = 1;
    std::vector<std::pair<std::size_t, std::size_t>> stack{{0, n - 1}};
    while (!stack.empty()) {
        const auto [a, b] = stack.back();
        stack.pop_back();
        if (b <= a + 1) continue;
        const double ax = line[a][0], ay = line[a][1], bx = line[b][0], by = line[b][1];
        const double L = std::hypot(bx - ax, by - ay);
        double best = -1.0;
        std::size_t at = a;
        for (std::size_t i = a + 1; i < b; ++i) {
            const double d = L > 1e-12 ? std::abs((bx - ax) * (ay - line[i][1]) - (ax - line[i][0]) * (by - ay)) / L
                                       : std::hypot(line[i][0] - ax, line[i][1] - ay);
            if (d > best) best = d, at = i;
        }
        if (best > tolerance) {
            keep[at] = 1;
            stack.push_back({a, at});
            stack.push_back({at, b});
        }
    }
    std::vector<std::array<double, 2>> out;
    for (std::size_t i = 0; i < n; ++i)
        if (keep[i]) out.push_back(line[i]);
    // closed: the last point drops when it lands on the first
    if (out.size() > 3 && std::hypot(out.back()[0] - out[0][0], out.back()[1] - out[0][1]) <= tolerance) out.pop_back();
    return out;
}

std::vector<float> reflection_window_weights(const ReflectionWindow& win, int width, int height) {
    std::vector<float> out(std::size_t(std::max(width, 0)) * std::size_t(std::max(height, 0)), 0.0f);
    if (width <= 0 || height <= 0 || !reflection_window_error(win).empty()) return out;
    const double W = width, H = height;
    const double f = double(win.feather) * H;
    if (win.free) {
        // Signed distance from the filled outline: to the nearest pixel outside (inside) for pixels inside (outside),
        // less half a pixel, so the edge sits between the two.
        const auto poly = reflection_window_outline(win, width, height);
        const std::vector<std::uint8_t> in = fill_polygon(poly, width, height);
        std::vector<std::uint8_t> out_site(in.size());
        bool any_in = false, any_out = false;
        for (std::size_t i = 0; i < in.size(); ++i) out_site[i] = !in[i], any_in |= bool(in[i]), any_out |= !in[i];
        if (!any_in) return out;
        const std::vector<double> to_in = edt_distance(in, width, height);
        const std::vector<double> to_out = any_out ? edt_distance(out_site, width, height) : std::vector<double>(in.size(), 1e300);
        for (std::size_t i = 0; i < in.size(); ++i) {
            const double d = in[i] ? -(std::min(to_out[i], 1e6) - 0.5) : to_in[i] - 0.5;
            out[i] = edge_weight(d, f);
        }
        return out;
    }
    // In pixels: the window's half sizes, its centre, and the feather; distances are signed (inside < 0).
    const double hx = 0.5 * double(win.w) * W, hy = 0.5 * double(win.h) * H;
    const double cx = double(win.cx) * W, cy = double(win.cy) * H;
    const double a = double(win.angle_deg) * kPi / 180.0;
    const double ca = std::cos(a), sa = std::sin(a);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const double dx = (x + 0.5) - cx, dy = (y + 0.5) - cy;
            const double u = ca * dx + sa * dy, v = -sa * dx + ca * dy;   // into the window's own axes
            double d;   // signed distance to the edge, pixels
            if (win.ellipse) {
                // Distance along the ray through the point, scaled to the ellipse: exact on the axes, close elsewhere.
                const double r = std::sqrt((u / hx) * (u / hx) + (v / hy) * (v / hy));
                const double len = std::sqrt(u * u + v * v);
                d = r > 1e-12 ? len * (1.0 - 1.0 / r) : -std::min(hx, hy);
            } else {
                const double qx = std::abs(u) - hx, qy = std::abs(v) - hy;
                const double outside = std::sqrt(std::max(qx, 0.0) * std::max(qx, 0.0) + std::max(qy, 0.0) * std::max(qy, 0.0));
                d = outside + std::min(std::max(qx, qy), 0.0);
            }
            out[std::size_t(y) * std::size_t(width) + std::size_t(x)] = edge_weight(d, f);
        }
    return out;
}

// ---- Keys (1.5, 10 Dec 2026) ---------------------------------------------------------------------------------------
void sort_reflection_keys(std::vector<ReflectionKey>& keys) {
    std::stable_sort(keys.begin(), keys.end(), [](const ReflectionKey& a, const ReflectionKey& b) { return a.frame < b.frame; });
    std::vector<ReflectionKey> out;
    out.reserve(keys.size());
    for (auto& k : keys) {
        if (!out.empty() && out.back().frame == k.frame) out.back() = std::move(k);   // the later one wins
        else out.push_back(std::move(k));
    }
    keys = std::move(out);
}

namespace {
// The two keys around `frame` and how far between them (0: a, 1: b); keys sorted and not empty.
std::tuple<const ReflectionKey*, const ReflectionKey*, double> keys_around(const std::vector<ReflectionKey>& keys, int frame) noexcept {
    if (frame <= keys.front().frame) return {&keys.front(), &keys.front(), 0.0};
    if (frame >= keys.back().frame) return {&keys.back(), &keys.back(), 0.0};
    // Tracked shots can have a key on every frame.
    const auto it = std::lower_bound(keys.begin(), keys.end(), frame,
                                     [](const ReflectionKey& k, int f) { return k.frame < f; });
    const ReflectionKey &a = *(it - 1), &b = *it;
    const double t = b.frame > a.frame ? double(frame - a.frame) / double(b.frame - a.frame) : 0.0;
    return {&a, &b, t};
}
float lerp(float a, float b, double t) { return float(double(a) + (double(b) - double(a)) * t); }
}  // namespace

ReflectionWindow reflection_window_at(const std::vector<ReflectionKey>& keys, int frame, const ReflectionWindow& fallback) {
    if (keys.empty()) return fallback;
    const auto [a, b, t] = keys_around(keys, frame);
    ReflectionWindow w;
    w.ellipse = fallback.ellipse;   // the shot's shape
    w.cx = lerp(a->window.cx, b->window.cx, t), w.cy = lerp(a->window.cy, b->window.cy, t);
    w.w = lerp(a->window.w, b->window.w, t), w.h = lerp(a->window.h, b->window.h, t);
    w.angle_deg = lerp(a->window.angle_deg, b->window.angle_deg, t);
    w.feather = lerp(a->window.feather, b->window.feather, t);
    // 10 Dec 2026: a free shape's points, point by point between keys with as many points; else the earlier key's
    w.free = fallback.free, w.smooth = fallback.smooth;
    if (w.free) {
        const auto& pa = a->window.points.empty() ? fallback.points : a->window.points;
        const auto& pb = b->window.points.empty() ? fallback.points : b->window.points;
        w.points = pa;
        if (pa.size() == pb.size())
            for (std::size_t i = 0; i < pa.size(); ++i) w.points[i] = {lerp(pa[i][0], pb[i][0], t), lerp(pa[i][1], pb[i][1], t)};
    }
    return w;
}

double reflection_amount_at(const std::vector<ReflectionKey>& keys, int frame, double fallback) noexcept {
    if (keys.empty()) return fallback;
    const auto [a, b, t] = keys_around(keys, frame);
    return a->amount + (b->amount - a->amount) * t;
}

}  // namespace rudra
