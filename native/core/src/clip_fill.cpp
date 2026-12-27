#include "rudra/core/clip_fill.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>

#include "rudra/core/baseline.hpp"
#include "parallel.hpp"

namespace rudra {
namespace {

// The SDR's own luma weights: the baseline is in the source's primaries.
constexpr float kLuma[3] = {0.2126f, 0.7152f, 0.0722f};
constexpr float kTiny = 1e-8f;
constexpr float kInf = std::numeric_limits<float>::infinity();

float smooth01(float x) noexcept {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

float sigmoidf(float x) noexcept { return 1.0f / (1.0f + std::exp(-x)); }

float luma_of(const float v[3]) noexcept { return kLuma[0] * v[0] + kLuma[1] * v[1] + kLuma[2] * v[2]; }

// Two-pass chamfer distance (1, sqrt 2) from the seeds (dist 0), carrying the
// seed's label. Pixels never reached keep kInf and label -1.
void chamfer(std::vector<float>& dist, std::vector<int>& label, int h, int w) {
    constexpr float kD = 1.41421356f;
    auto relax = [&](std::size_t i, std::size_t j, float step) {
        const float d = dist[j] + step;
        if (d < dist[i]) {
            dist[i] = d;
            label[i] = label[j];
        }
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
            if (x > 0) relax(i, i - 1, 1.0f);
            if (y > 0) {
                relax(i, i - std::size_t(w), 1.0f);
                if (x > 0) relax(i, i - std::size_t(w) - 1, kD);
                if (x + 1 < w) relax(i, i - std::size_t(w) + 1, kD);
            }
        }
    for (int y = h - 1; y >= 0; --y)
        for (int x = w - 1; x >= 0; --x) {
            const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
            if (x + 1 < w) relax(i, i + 1, 1.0f);
            if (y + 1 < h) {
                relax(i, i + std::size_t(w), 1.0f);
                if (x + 1 < w) relax(i, i + std::size_t(w) + 1, kD);
                if (x > 0) relax(i, i + std::size_t(w) - 1, kD);
            }
        }
}

constexpr std::size_t kMaxFillPlanes = 8;

// fn(i) for i in [0, n), split over a few threads. Every use writes only its
// own index, so the result does not depend on the thread count.
template <class F>
void for_each_index(std::size_t n, F&& fn) {
    detail::parallel_chunks(n, detail::worker_count(n), [&](int, std::size_t b, std::size_t e) {
        for (std::size_t i = b; i < e; ++i) fn(i);
    });
}

struct Level {
    int h = 0, w = 0;
    std::vector<std::vector<float>> v;
    std::vector<float> wt;
};

}  // namespace

void fill_missing(std::vector<std::vector<float>>& planes, const std::vector<float>& weight, int height, int width,
                  int relax_iterations) {
    const std::size_t n = std::size_t(height) * std::size_t(width);
    const std::size_t k = planes.size();
    if (k == 0 || n == 0) return;
    assert(k <= kMaxFillPlanes);
    bool any_known = false, any_missing = false;
    for (float wt : weight) (wt > 0.0f ? any_known : any_missing) = true;
    if (!any_missing) return;
    if (!any_known) {
        for (auto& p : planes) std::fill(p.begin(), p.end(), 0.0f);
        return;
    }

    // Push: 2x2 weighted means, level by level, down to one pixel (or until
    // nothing is missing). Level 0 is the caller's planes, read in place.
    std::vector<Level> levels;
    auto push = [k](int fh, int fw, auto value, auto wt_of) {
        Level c;
        c.h = (fh + 1) / 2;
        c.w = (fw + 1) / 2;
        const std::size_t cn = std::size_t(c.h) * std::size_t(c.w);
        c.v.assign(k, std::vector<float>(cn, 0.0f));
        c.wt.assign(cn, 0.0f);
        for_each_index(cn, [&](std::size_t ci) {
                const int y = int(ci / std::size_t(c.w)), x = int(ci % std::size_t(c.w));
                double W = 0.0;
                double acc[kMaxFillPlanes] = {};
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx) {
                        const int fy = 2 * y + dy, fx = 2 * x + dx;
                        if (fy >= fh || fx >= fw) continue;
                        const std::size_t fi = std::size_t(fy) * std::size_t(fw) + std::size_t(fx);
                        const double wt = wt_of(fi);
                        if (wt <= 0.0) continue;
                        W += wt;
                        for (std::size_t p = 0; p < k; ++p) acc[p] += wt * value(p, fi);
                    }
                if (W > 0.0)
                    for (std::size_t p = 0; p < k; ++p) c.v[p][ci] = float(acc[p] / W);
                c.wt[ci] = float(std::min(W, 1.0));
            });
        return c;
    };
    levels.push_back(push(height, width, [&](std::size_t p, std::size_t i) { return planes[p][i]; },
                          [&](std::size_t i) { return double(std::clamp(weight[i], 0.0f, 1.0f)); }));
    while (levels.back().h > 1 || levels.back().w > 1) {
        const Level& f = levels.back();
        if (std::all_of(f.wt.begin(), f.wt.end(), [](float v) { return v >= 1.0f; })) break;
        levels.push_back(push(f.h, f.w, [&f](std::size_t p, std::size_t i) { return f.v[p][i]; },
                              [&f](std::size_t i) { return double(f.wt[i]); }));
    }

    // Jacobi sweeps over the listed pixels of a plane set (the rest fixed).
    auto relax = [k](std::vector<std::vector<float>>& v, int h, int w, const std::vector<std::size_t>& miss,
                     int iterations) {
        std::vector<float> next(miss.size());
        for (std::size_t p = 0; p < k; ++p) {
            auto& pl = v[p];
            for (int it = 0; it < iterations; ++it) {
                for_each_index(miss.size(), [&](std::size_t m) {
                    const std::size_t i = miss[m];
                    const int y = int(i / std::size_t(w)), x = int(i % std::size_t(w));
                    float s = 0.0f;
                    int cnt = 0;
                    if (x > 0) { s += pl[i - 1]; ++cnt; }
                    if (x + 1 < w) { s += pl[i + 1]; ++cnt; }
                    if (y > 0) { s += pl[i - std::size_t(w)]; ++cnt; }
                    if (y + 1 < h) { s += pl[i + std::size_t(w)]; ++cnt; }
                    next[m] = cnt ? s / float(cnt) : pl[i];
                });
                for (std::size_t m = 0; m < miss.size(); ++m) pl[miss[m]] = next[m];
            }
        }
    };
    // Pull: each level's missing share from the coarser one, bilinear, then
    // a few sweeps there over what was missing: relaxed coarse to fine, so a
    // handful per level does what hundreds at full size would.
    auto pull = [k](std::vector<std::vector<float>>& v, std::vector<float>& wt, int fh, int fw, const Level& c,
                    std::vector<std::size_t>& miss) {
        miss.clear();
        for (int y = 0; y < fh; ++y)
            for (int x = 0; x < fw; ++x) {
                const std::size_t fi = std::size_t(y) * std::size_t(fw) + std::size_t(x);
                const float w0 = std::clamp(wt[fi], 0.0f, 1.0f);
                if (w0 >= 1.0f) continue;
                if (w0 <= 0.0f) miss.push_back(fi);
                const double u = (x + 0.5) * 0.5 - 0.5, vv = (y + 0.5) * 0.5 - 0.5;
                const int x0 = std::clamp(int(std::floor(u)), 0, c.w - 1), y0 = std::clamp(int(std::floor(vv)), 0, c.h - 1);
                const int x1 = std::min(x0 + 1, c.w - 1), y1 = std::min(y0 + 1, c.h - 1);
                const float fx = float(std::clamp(u - std::floor(u), 0.0, 1.0));
                const float fy = float(std::clamp(vv - std::floor(vv), 0.0, 1.0));
                const std::size_t i00 = std::size_t(y0) * std::size_t(c.w) + std::size_t(x0);
                const std::size_t i01 = std::size_t(y0) * std::size_t(c.w) + std::size_t(x1);
                const std::size_t i10 = std::size_t(y1) * std::size_t(c.w) + std::size_t(x0);
                const std::size_t i11 = std::size_t(y1) * std::size_t(c.w) + std::size_t(x1);
                for (std::size_t p = 0; p < k; ++p) {
                    const auto& cv = c.v[p];
                    const float up = (cv[i00] * (1 - fx) + cv[i01] * fx) * (1 - fy) + (cv[i10] * (1 - fx) + cv[i11] * fx) * fy;
                    v[p][fi] = w0 * v[p][fi] + (1.0f - w0) * up;
                }
            }
    };
    std::vector<std::size_t> miss;
    for (int l = int(levels.size()) - 2; l >= 0; --l) {
        Level& f = levels[std::size_t(l)];
        pull(f.v, f.wt, f.h, f.w, levels[std::size_t(l) + 1], miss);
        std::fill(f.wt.begin(), f.wt.end(), 1.0f);
        relax(f.v, f.h, f.w, miss, 4);
    }
    std::vector<float> wt0(weight);
    pull(planes, wt0, height, width, levels[0], miss);
    relax(planes, height, width, miss, relax_iterations);
}

namespace {

void gaussian_blur(std::vector<float>& a, int h, int w, double sigma);

// A normalised Gaussian (smooth_px): each plane's values where weight > 0,
// averaged over their weighted neighbours only; pixels of weight 0 untouched.
void weighted_smooth(std::vector<float>& v, const std::vector<float>& weight, int h, int w, double sigma) {
    const std::size_t n = v.size();
    std::vector<float> num(n), den(weight);
    for (std::size_t i = 0; i < n; ++i) num[i] = v[i] * weight[i];
    gaussian_blur(num, h, w, sigma);
    gaussian_blur(den, h, w, sigma);
    for (std::size_t i = 0; i < n; ++i)
        if (weight[i] > 0.0f && den[i] > 1e-6f) v[i] = num[i] / den[i];
}

// How far from anything clipped the fill looks (px): the glow ring is at most
// 32 px, so a margin past it is all the clean picture the fill ever reads.
constexpr int kMargin = 40;
// smooth_px: how far below its own baseline a lossy source's noisy peak may go.
constexpr double kSmoothFloorEv = 1.0;

// Where a crop sits in the frame it came from.
struct FrameRef {
    std::size_t pixels = 0;
    int x0 = 0, y0 = 0, width = 0, height = 0;
};

float clip_weight(float code, float soft, float hard) noexcept {
    code = std::clamp(code, 0.0f, 1.0f);
    return code > soft ? smooth01((code - soft) / (hard - soft)) : 0.0f;
}

// `source`: the frame's own codes, when `sdr` is a denoised copy (a lossy source). What is clipped,
// and how much, is read from them (code review, 19 Nov 2026): denoising moves an isolated clipped
// pixel's chroma off white, and it then read as partly clipped, its fully clipped region gone. The
// denoised codes are only what the fill estimates from.
ClipFill reconstruct_crop(const SdrImage& sdr, float corpus_ev, const ClipFillOptions& opt, const FrameRef& frame,
                          const PlanarBuffer* source = nullptr) {
    ClipFill out;
    const int h = sdr.height(), w = sdr.width();
    const std::size_t n = std::size_t(h) * std::size_t(w);
    const PlanarBuffer& s = sdr.buffer();
    const PlanarBuffer& classify = source && source->height() == h && source->width() == w ? *source : s;
    const float soft = float(opt.soft_code), hard = float(std::max(opt.clip_code, opt.soft_code + 1e-4));

    std::vector<float> wc[3];
    for (int c = 0; c < 3; ++c) {
        wc[c].resize(n);
        const float* p = classify.plane(c);
        for (std::size_t i = 0; i < n; ++i) wc[c][i] = clip_weight(p[i], soft, hard);
    }

    // The work area: within kMargin of anything clipped. Nothing outside it
    // is read, so the baseline and the logs are computed only inside.
    std::vector<float> d_work(n, kInf);
    std::vector<int> unused(n, -1);
    for (std::size_t i = 0; i < n; ++i)
        if (wc[0][i] > 0.0f || wc[1][i] > 0.0f || wc[2][i] > 0.0f) d_work[i] = 0.0f;
    chamfer(d_work, unused, h, w);
    std::vector<std::uint8_t> work(n);
    for (std::size_t i = 0; i < n; ++i) work[i] = d_work[i] <= float(kMargin);

    // The analytic baseline (no curve) and each pixel's class.
    std::vector<float> b[3];
    for (int c = 0; c < 3; ++c) {
        b[c].assign(n, 0.0f);
        const float* p = s.plane(c);
        for_each_index(n, [&](std::size_t i) {
            if (work[i]) b[c][i] = baseline_value(std::clamp(p[i], 0.0f, 1.0f), corpus_ev);
        });
    }
    enum : std::uint8_t { kClean, kPartial, kFull };
    std::vector<std::uint8_t> cls(n);
    std::size_t n_partial = 0, n_full = 0;
    for (std::size_t i = 0; i < n; ++i) {
        // Clean: no channel near white. Full: every channel at or past
        // clip_code, nothing left to go on. Partial: the rest, where at least
        // one channel still says something (weight 1 - w).
        int touched = 0, gone = 0;
        for (int c = 0; c < 3; ++c) {
            touched += wc[c][i] > 0.0f;
            gone += wc[c][i] >= 1.0f;
        }
        cls[i] = touched == 0 ? kClean : gone == 3 ? kFull : kPartial;
        n_partial += cls[i] == kPartial;
        n_full += cls[i] == kFull;
    }
    out.partial_pct = 100.0 * double(n_partial) / double(frame.pixels);
    out.full_pct = 100.0 * double(n_full) / double(frame.pixels);

    // Targets start at the baseline.
    std::vector<float> t[3] = {b[0], b[1], b[2]};

    // Stage 1: chroma (log2 channel over log2 luma) of the clean pixels,
    // carried into everything else; the partly clipped pixels' missing
    // channels from the ones they kept.
    if (n_partial > 0 && opt.partial) {
        const bool fade = opt.chroma_to_stops > opt.chroma_from_stops;
        const float ceil_ly = std::log2(std::max(baseline_value(float(opt.clip_code), corpus_ev), kTiny));   // the ceiling the SDR clips at
        auto chroma_keep = [&](float ly) {
            if (!fade) return 1.0f;
            const float gap = ceil_ly - ly;
            return std::clamp(1.0f - float((gap - opt.chroma_from_stops) / (opt.chroma_to_stops - opt.chroma_from_stops)), 0.0f, 1.0f);
        };
        std::vector<std::vector<float>> q(3, std::vector<float>(n, 0.0f));
        std::vector<float> wt(n, 0.0f);
        for_each_index(n, [&](std::size_t i) {
            if (cls[i] != kClean || !work[i]) return;
            const float v[3] = {b[0][i], b[1][i], b[2][i]};
            const float ly = std::log2(std::max(luma_of(v), kTiny));
            // 1.2.7: a clean pixel far darker than the clip says little about the
            // highlight's colour (see ClipFillOptions::chroma_from_stops).
            const float keep = chroma_keep(ly);
            for (int c = 0; c < 3; ++c) q[std::size_t(c)][i] = keep * (std::log2(std::max(v[c], kTiny)) - ly);
            wt[i] = 1.0f;
        });
        fill_missing(q, wt, h, w);
        // log2 luma the kept channels say, each by how far below white it is
        std::vector<double> est_of(n, 0.0);   // double: off is bit-identical to the inline estimate
        std::vector<float> kept_of(n, 0.0f);
        for_each_index(n, [&](std::size_t i) {
            if (cls[i] != kPartial) return;
            double est = 0.0, kept = 0.0;
            for (int c = 0; c < 3; ++c) {
                const double k = 1.0 - double(wc[c][i]);
                est += k * (std::log2(std::max(b[c][i], kTiny)) - q[std::size_t(c)][i]);
                kept += k;
            }
            est_of[i] = est / kept;
            kept_of[i] = float(kept);
        });
        // A lossy source: the estimate over its partly clipped neighbours, by how
        // much each still says (its compression noise averages out, edges stay).
        if (opt.smooth_px > 0.0) {
            std::vector<float> e(est_of.begin(), est_of.end());
            weighted_smooth(e, kept_of, h, w, opt.smooth_px);
            for (std::size_t i = 0; i < n; ++i) est_of[i] = e[i];
        }
        // 1.2.7: each channel's lift, held to partial_outlier_stops over its partly
        // clipped neighbours' mean (see ClipFillOptions::partial_outlier_stops).
        const bool hold = opt.partial_outlier_stops > 0.0 && opt.partial_outlier_sigma_px > 0.0;
        std::vector<float> cap[3];
        if (hold) {
            std::vector<float> lift_c(n), wl(n);
            for (int c = 0; c < 3; ++c) {
                for (std::size_t i = 0; i < n; ++i) {
                    const bool on = cls[i] == kPartial && wc[c][i] > 0.0f;
                    wl[i] = on ? 1.0f : 0.0f;
                    lift_c[i] = on ? float(std::clamp(est_of[i] + q[std::size_t(c)][i] - std::log2(std::max(b[c][i], kTiny)), 0.0,
                                                      opt.max_partial_ev) *
                                           wc[c][i])
                                   : 0.0f;
                }
                cap[c] = lift_c;
                weighted_smooth(cap[c], wl, h, w, opt.partial_outlier_sigma_px);
                for (std::size_t i = 0; i < n; ++i) cap[c][i] += float(opt.partial_outlier_stops);
            }
        }
        // 1.5.2: see ClipFillOptions::near_white_lift_share. How small the light each pixel belongs to is: 1 to 0.
        std::vector<float> small;
        if (opt.near_white_lift_share > 0.0) {
            small.assign(n, 0.0f);
            std::vector<std::uint8_t> seen(n, 0);
            std::vector<std::size_t> area;
            const double lo = std::log2(std::max(opt.near_white_small, 1e-9));
            const double hi = lo + 2.0;
            for (std::size_t i0 = 0; i0 < n; ++i0) {
                if (cls[i0] == kClean || seen[i0]) continue;
                area.assign(1, i0);
                seen[i0] = 1;
                for (std::size_t k = 0; k < area.size(); ++k) {
                    const int y = int(area[k] / std::size_t(w)), x = int(area[k] % std::size_t(w));
                    for (int yy = std::max(y - 1, 0); yy <= std::min(y + 1, h - 1); ++yy)
                        for (int xx = std::max(x - 1, 0); xx <= std::min(x + 1, w - 1); ++xx) {
                            const std::size_t j = std::size_t(yy) * std::size_t(w) + std::size_t(xx);
                            if (cls[j] == kClean || seen[j]) continue;
                            seen[j] = 1;
                            area.push_back(j);
                        }
                }
                const double f = std::log2(double(area.size()) / double(frame.pixels));
                const float keep = 1.0f - smooth01(float((f - lo) / (hi - lo)));
                for (std::size_t j : area) small[j] = keep;
            }
        }
        const double ly_top = std::log2(double(baseline_value(1.0f, corpus_ev)));
        const auto near_white_hold = [&](double lift, std::size_t i) {
            if (small.empty() || !(small[i] > 0.0f)) return lift;
            const double lowest = std::log2(double(std::max(std::min({b[0][i], b[1][i], b[2][i]}), kTiny)));
            const double most = opt.near_white_lift_share * std::max(ly_top - lowest, 0.0);
            const double held = most > 0.0 ? most * (1.0 - std::exp(-lift / most)) : 0.0;
            return lift + double(small[i]) * (held - lift);
        };
        for_each_index(n, [&](std::size_t i) {
            if (cls[i] != kPartial) return;
            const double est = est_of[i];
            for (int c = 0; c < 3; ++c) {
                if (wc[c][i] == 0.0f) continue;
                const double lb = std::log2(std::max(b[c][i], kTiny));
                double lift = std::clamp(est + q[std::size_t(c)][i] - lb, 0.0, opt.max_partial_ev) * wc[c][i];
                if (hold) lift = std::min(lift, double(cap[c][i]));
                lift = near_white_hold(lift, i);
                t[c][i] = float(double(b[c][i]) * std::exp2(lift));
            }
            if (!opt.hue_order) return;
            // Two channels at the same ceiling say nothing about their ratio: the
            // neighbours' does. A fire's R and G both at 255 are R over G as
            // the flame around them, not yellow beside orange.
            int ref = -1;
            for (int c = 0; c < 3; ++c)
                if (wc[c][i] > 0.0f && (ref < 0 || q[std::size_t(c)][i] < q[std::size_t(ref)][i])) ref = c;
            const double lref = std::log2(std::max(double(t[ref][i]), double(kTiny)));
            for (int c = 0; c < 3; ++c) {
                if (c == ref || wc[c][i] == 0.0f) continue;
                const double lb = std::log2(std::max(b[c][i], kTiny));
                const double want = lref + q[std::size_t(c)][i] - q[std::size_t(ref)][i];
                const double lift = near_white_hold(std::clamp(want - lb, 0.0, opt.max_partial_ev) * std::min(wc[c][i], wc[ref][i]), i);
                t[c][i] = std::max(t[c][i], float(double(b[c][i]) * std::exp2(lift)));
            }
        });
    }

    // Stages 2 and 3: the fully clipped regions.
    if (n_full > 0) {
        // Luma and chroma of everything not fully clipped, filled across.
        std::vector<std::vector<float>> f(4, std::vector<float>(n, 0.0f));   // log2 Y, q r, g, b
        std::vector<float> known(n, 0.0f);
        for_each_index(n, [&](std::size_t i) {
            if (cls[i] == kFull || !work[i]) return;
            const float v[3] = {t[0][i], t[1][i], t[2][i]};
            const float ly = std::log2(std::max(luma_of(v), kTiny));
            f[0][i] = ly;
            for (int c = 0; c < 3; ++c) f[std::size_t(c) + 1][i] = std::log2(std::max(v[c], kTiny)) - ly;
            known[i] = 1.0f;
        });
        const bool any_known = n_full < n;
        if (any_known) fill_missing(f, known, h, w);
        else {
            const float ceil = baseline_value(1.0f, corpus_ev);
            std::fill(f[0].begin(), f[0].end(), std::log2(ceil));
        }

        // Regions: 8-connected components of the fully clipped pixels.
        std::vector<int> label(n, -1);
        std::vector<std::size_t> stack;
        int regions = 0;
        for (std::size_t i0 = 0; i0 < n; ++i0) {
            if (cls[i0] != kFull || label[i0] >= 0) continue;
            label[i0] = regions;
            stack.push_back(i0);
            while (!stack.empty()) {
                const std::size_t i = stack.back();
                stack.pop_back();
                const int y = int(i / std::size_t(w)), x = int(i % std::size_t(w));
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int yy = y + dy, xx = x + dx;
                        if (yy < 0 || yy >= h || xx < 0 || xx >= w) continue;
                        const std::size_t j = std::size_t(yy) * std::size_t(w) + std::size_t(xx);
                        if (cls[j] == kFull && label[j] < 0) {
                            label[j] = regions;
                            stack.push_back(j);
                        }
                    }
            }
            ++regions;
        }

        // Inside: distance to the nearest pixel that is not fully clipped.
        std::vector<float> d_in(n, kInf);
        std::vector<int> dummy(n, -1);
        for (std::size_t i = 0; i < n; ++i)
            if (cls[i] != kFull) d_in[i] = 0.0f;
        if (any_known) chamfer(d_in, dummy, h, w);
        // Outside: distance to the nearest region, and which.
        std::vector<float> d_out(n, kInf);
        std::vector<int> near(n, -1);
        for (std::size_t i = 0; i < n; ++i)
            if (cls[i] == kFull) {
                d_out[i] = 0.0f;
                near[i] = label[i];
            }
        chamfer(d_out, near, h, w);

        std::vector<ClipRegion> reg(static_cast<std::size_t>(regions));
        std::vector<double> radius(reg.size(), 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            if (label[i] < 0) continue;
            ClipRegion& r = reg[std::size_t(label[i])];
            ++r.pixels;
            const double d = any_known ? d_in[i] : double(std::max(h, w));
            if (d > radius[std::size_t(label[i])] || r.pixels == 1) {
                radius[std::size_t(label[i])] = d;
                r.x = int(i % std::size_t(w));
                r.y = int(i / std::size_t(w));
            }
        }
        // The ring outside each region: its edge level, and the slope of the
        // glow (log2 Y against distance) as a least-squares line.
        struct Ring { double n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0, edge_n = 0, edge_sum = 0; };
        std::vector<Ring> ring(reg.size());
        for (std::size_t i = 0; i < n; ++i) {
            if (cls[i] == kFull || near[i] < 0) continue;
            const std::size_t r = std::size_t(near[i]);
            const double span = std::clamp(radius[r], 3.0, 32.0);
            const double d = d_out[i];
            if (d > span) continue;
            Ring& g = ring[r];
            const double ly = f[0][i];
            if (d <= 1.5) { g.edge_n += 1; g.edge_sum += ly; }
            // The slope from clean pixels only: near white the inverse is
            // steep and 8-bit codes are far apart in it, so a ring through
            // the touched band reads quantisation as glow.
            if (opt.slope_from_clean && cls[i] != kClean) continue;
            g.n += 1; g.sx += d; g.sy += ly; g.sxx += d * d; g.sxy += d * ly;
        }
        // What clipped is at least the ceiling: the level a fill starts from.
        const double ly_ceiling = std::log2(double(baseline_value(1.0f, corpus_ev)));
        std::vector<double> dome(reg.size(), 0.0), edge_ly(reg.size(), 0.0), centre_nits(reg.size(), 0.0);
        for (std::size_t r = 0; r < reg.size(); ++r) {
            ClipRegion& R = reg[r];
            const Ring& g = ring[r];
            R.radius_px = radius[r];
            R.fraction = double(R.pixels) / double(frame.pixels);
            R.large = R.fraction >= opt.large_fraction;
            edge_ly[r] = std::max(g.edge_n > 0 ? g.edge_sum / g.edge_n : double(f[0][std::size_t(R.y) * std::size_t(w) + std::size_t(R.x)]),
                                  ly_ceiling);
            R.edge_nits = std::exp2(edge_ly[r]) * 10000.0;
            // The level the dome stands on at its deepest point: the peak is
            // set against it, so an override's nits are what the centre gets.
            {
                const std::size_t c = std::size_t(R.y) * std::size_t(w) + std::size_t(R.x);
                const float bv[3] = {b[0][c], b[1][c], b[2][c]};
                centre_nits[r] = std::exp2(std::max(double(f[0][c]), double(std::log2(std::max(luma_of(bv), kTiny))))) * 10000.0;
            }
            double slope = 0.0;
            const double var = g.n * g.sxx - g.sx * g.sx;
            if (g.n >= 3 && var > 1e-9) slope = (g.n * g.sxy - g.sx * g.sy) / var;
            R.glow_ev_per_px = std::max(0.0, -slope);
            const double rad = std::max(R.radius_px, 1.0);
            double a = opt.glow_scale * R.glow_ev_per_px * rad * 0.5;   // the dome's slope at the edge matches the glow's
            if (R.large) a = std::clamp(a, 0.0, opt.large_max_ev);
            else {
                const double most = std::max(std::log2(opt.source_max_nits / std::max(centre_nits[r], 1e-6)), 0.0);
                a = std::min(std::max(a, opt.source_min_ev), most);
            }
            dome[r] = a;
        }
        for (const ClipOverride& o : opt.overrides) {
            if (!(o.nits > 0.0)) continue;
            const int x = int(o.x * frame.width) - frame.x0, y = int(o.y * frame.height) - frame.y0;
            if (x < 0 || y < 0 || x >= w || y >= h) continue;
            const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
            if (near[i] < 0 || d_out[i] > 4.0f) continue;   // a click within 4 px of a region picks it
            const std::size_t r = std::size_t(near[i]);
            dome[r] = std::max(0.0, std::log2(o.nits / std::max(centre_nits[r], 1e-6)));
            reg[r].overridden = true;
        }

        for_each_index(n, [&](std::size_t i) {
            if (cls[i] != kFull) return;
            const std::size_t r = std::size_t(label[i]);
            const double rad = std::max(reg[r].radius_px, 1.0);
            const double u = std::clamp((any_known ? double(d_in[i]) : rad) / rad, 0.0, 1.0);
            const float bv[3] = {b[0][i], b[1][i], b[2][i]};
            const double ly = std::max(double(f[0][i]), double(std::log2(std::max(luma_of(bv), kTiny)))) +
                              dome[r] * (2.0 * u - u * u);
            // The core runs halfway toward white, a sky's as a source's: inside a
            // fully clipped region every channel was at least at the ceiling, and
            // carrying the edge's hue all the way in turned a blown sun in a blue
            // sky cyan (31 Oct 2026). On the cp8 clip benches (ev1, ev2) it lowers
            // the chroma error in fully clipped pixels, 0.0276 -> 0.0270 and
            // 0.0280 -> 0.0270, and leaves the luminance error as it was.
            // The chroma is renormalised so the luma is the one asked for.
            const double keep = 1.0 - 0.5 * u;
            double cq[3], norm = 0.0;
            for (int c = 0; c < 3; ++c) {
                cq[c] = keep * f[std::size_t(c) + 1][i];
                norm += double(kLuma[c]) * std::exp2(cq[c]);
            }
            norm = std::log2(std::max(norm, 1e-12));
            for (int c = 0; c < 3; ++c) {
                const double lb = std::log2(std::max(b[c][i], kTiny));
                const double lt = std::max(ly + cq[c] - norm, lb);   // never below what clipped
                t[c][i] = float(double(b[c][i]) * std::exp2(lt - lb));
            }
        });
        for (std::size_t r = 0; r < reg.size(); ++r) {
            const std::size_t i = std::size_t(reg[r].y) * std::size_t(w) + std::size_t(reg[r].x);
            const float v[3] = {t[0][i], t[1][i], t[2][i]};
            reg[r].peak_nits = double(luma_of(v)) * 10000.0;
        }
        out.regions = std::move(reg);
    }

    out.gain_log2 = PlanarBuffer(3, h, w);
    for (int c = 0; c < 3; ++c) {
        float* g = out.gain_log2.plane(c);
        for_each_index(n, [&](std::size_t i) {
            if (work[i] && t[c][i] > b[c][i]) g[i] = std::log2(std::max(t[c][i], kTiny)) - std::log2(std::max(b[c][i], kTiny));
        });
    }
    // A lossy source: near white the inverse is steep (codes 250 and 254 are
    // stops apart), so a JPEG's few codes of noise there are stops of noise in
    // the baseline itself, a lift or not. Each channel's target (log2) over its
    // touched neighbours, taken in by how near white the channel is: the core
    // smooth, the edge of the clipped area its own. Here the gain may go below
    // 0 (a noise peak over its neighbours), at most smooth_floor_ev.
    // 1.5 (3 Dec 2026, 09V's purple specks, reports/specks_09v_bisect_fix.md): taken per channel, the part below 0
    // pulled a near-white's clipped green and blue down to their neighbours while red, under the clip zone, stayed:
    // (249, 254, 253) came out green lowest, purple. Each channel keeps its own lift and its own darkening, as
    // before, unless that darkening would leave the pixel a lowest channel its own codes do not have (as
    // lossy_denoised's rule); then the darkening is one amount for the pixel, the channels' mean weighted by how
    // near white each is, given to all three, so it cannot reorder them. A flame whose clipped red is darkened
    // alone keeps its lowest channel, and its smoothing.
    if (opt.smooth_px > 0.0) {
        std::vector<float> lt(n), wt(n);
        std::vector<float> lift[3], dark[3], wsum[3];
        for (int c = 0; c < 3; ++c) {
            float* g = out.gain_log2.plane(c);
            lift[c].assign(n, 0.0f);
            dark[c].assign(n, 0.0f);
            wsum[c].assign(n, 0.0f);
            for (std::size_t i = 0; i < n; ++i) {
                const bool touched = work[i] && cls[i] != kClean;
                wt[i] = touched ? (cls[i] == kFull ? 1.0f : wc[c][i]) : 0.0f;
                lt[i] = touched ? std::log2(std::max(b[c][i], kTiny)) + g[i] : 0.0f;
            }
            std::vector<float> ls = lt;
            weighted_smooth(ls, wt, h, w, opt.smooth_px);
            for (std::size_t i = 0; i < n; ++i) {
                if (wt[i] <= 0.0f) {
                    lift[c][i] = g[i];
                    continue;
                }
                const float lb = std::log2(std::max(b[c][i], kTiny));
                const float target = lt[i] + wt[i] * (ls[i] - lt[i]);
                const float gc = std::max(target - lb, -float(kSmoothFloorEv));
                lift[c][i] = std::max(gc, 0.0f);
                dark[c][i] = std::min(gc, 0.0f);
                wsum[c][i] = wt[i];
            }
        }
        // Judged as the master lights it, not on this fill's own steep baseline (where codes 249 and 254 are stops
        // apart and nothing reorders): the pixel's codes read with a 2.4 gamma, the flattest near white of the
        // Source curves, where 249 and 254 are 0.07 stop apart.
        auto lowest = [](float a, float b2, float c2) { return a <= b2 && a <= c2 ? 0 : (b2 <= c2 ? 1 : 2); };
        for_each_index(n, [&](std::size_t i) {
            float lc[3], f[3];
            for (int c = 0; c < 3; ++c) {
                lc[c] = 2.4f * std::log2(std::max(classify.plane(c)[i], 1.0f / 4096.0f));
                f[c] = lc[c] + lift[c][i] + dark[c][i];
            }
            const bool reorders = lowest(f[0], f[1], f[2]) != lowest(lc[0], lc[1], lc[2]);
            const float wtot = wsum[0][i] + wsum[1][i] + wsum[2][i];
            const float shared = reorders && wtot > 0.0f
                                     ? (wsum[0][i] * dark[0][i] + wsum[1][i] * dark[1][i] + wsum[2][i] * dark[2][i]) / wtot
                                     : 0.0f;
            // 1.5 (5 Dec 2026, row 24, configs/experiments/row24_partial_lift_shared_1_5.json): the 09V specks left
            // after 3 Dec are near-whites (253/253/253) the smoothing LIFTS red over green. A partly clipped pixel's
            // own codes still carry its colour, so there a reordering lift is shared as the darkening is. A fully
            // clipped pixel keeps per-channel lifts: there the fill recovers a colour the codes lost.
            const bool share_lift = reorders && wtot > 0.0f && opt.partial_lift_shared && cls[i] == kPartial;
            const float shared_lift = share_lift
                                          ? (wsum[0][i] * lift[0][i] + wsum[1][i] * lift[1][i] + wsum[2][i] * lift[2][i]) / wtot
                                          : 0.0f;
            // 6 Dec 2026 (row 24 again, configs/experiments/row24b_partial_lift_soft_1_5.json): the share was all or
            // nothing, so a near-white whose noise only just reorders it switched between per-channel and shared from
            // frame to frame (water: +0.013 stop of flicker). It now comes in by how far the per-channel lift would
            // push the old lowest channel above the new one: none at 0, all of it from partial_lift_soft_stops (a speck
            // is 0.6 stop), so the result moves smoothly as the codes do. partial_lift_soft_stops 0: the 5 Dec rule.
            float share_w = share_lift ? 1.0f : 0.0f;
            if (share_lift && opt.partial_lift_soft_stops > 0.0) {
                const int lo0 = lowest(lc[0], lc[1], lc[2]);
                const float margin = std::max(0.0f, f[lo0] - std::min({f[0], f[1], f[2]}));
                share_w = smooth01(margin / float(opt.partial_lift_soft_stops));
            }
            for (int c = 0; c < 3; ++c)
                out.gain_log2.plane(c)[i] = (share_w > 0.0f ? (1.0f - share_w) * lift[c][i] + share_w * shared_lift : lift[c][i]) +
                                            (reorders ? shared : dark[c][i]);
        });
    }
    // 1.5.2: see ClipFillOptions::near_white_hue_from. Last, so nothing after it moves the colour again.
    if (opt.near_white_hue_to > opt.near_white_hue_from) {
        float* g[3] = {out.gain_log2.plane(0), out.gain_log2.plane(1), out.gain_log2.plane(2)};
        for_each_index(n, [&](std::size_t i) {
            if (!work[i] || cls[i] == kClean) return;
            // the frame's own codes: a lossy source's denoised copy (s) can have lost a small lamp's white
            const float low = std::min({classify.plane(0)[i], classify.plane(1)[i], classify.plane(2)[i]});
            const float near_white = smooth01(float((low - opt.near_white_hue_from) / (opt.near_white_hue_to - opt.near_white_hue_from)));
            if (near_white <= 0.0f) return;
            const float bv[3] = {b[0][i], b[1][i], b[2][i]};
            const float tv[3] = {b[0][i] * std::exp2(g[0][i]), b[1][i] * std::exp2(g[1][i]), b[2][i] * std::exp2(g[2][i])};
            const float one = std::log2(std::max(luma_of(tv), kTiny)) - std::log2(std::max(luma_of(bv), kTiny));
            for (float* p : g) p[i] += near_white * (one - p[i]);
        });
    }
    return out;
}

// Separable Gaussian, edges clamped, in place on one plane.
void gaussian_blur(std::vector<float>& a, int h, int w, double sigma) {
    const int r = std::max(1, int(std::ceil(3.0 * sigma)));
    std::vector<float> k(std::size_t(2 * r + 1));
    double sum = 0.0;
    for (int i = -r; i <= r; ++i) sum += k[std::size_t(i + r)] = float(std::exp(-0.5 * double(i) * double(i) / (sigma * sigma)));
    for (float& v : k) v = float(double(v) / sum);
    std::vector<float> tmp(a.size());
    // Visit adjacent pixels together, keeping each sum in kernel order.
    // Clamp the horizontal borders once per row and the vertical index once per tap.
    std::vector<double> sums(static_cast<std::size_t>(w));
    std::vector<float> padded(std::size_t(w) + 2 * std::size_t(r));
    for (int y = 0; y < h; ++y) {
        const auto offset = std::size_t(y) * std::size_t(w);
        const float* row = a.data() + offset;
        std::fill_n(padded.begin(), r, row[0]);
        std::copy_n(row, w, padded.begin() + r);
        std::fill_n(padded.begin() + r + w, r, row[w - 1]);
        std::fill(sums.begin(), sums.end(), 0.0);
        for (std::size_t j = 0; j < k.size(); ++j) {
            const double weight = k[j];
            const float* src = padded.data() + j;
            for (int x = 0; x < w; ++x) sums[x] += weight * src[x];
        }
        for (int x = 0; x < w; ++x) tmp[offset + x] = float(sums[x]);
    }
    for (int y = 0; y < h; ++y) {
        std::fill(sums.begin(), sums.end(), 0.0);
        for (int i = -r; i <= r; ++i) {
            const double weight = k[std::size_t(i + r)];
            const float* src = tmp.data() + std::size_t(std::clamp(y + i, 0, h - 1)) * std::size_t(w);
            for (int x = 0; x < w; ++x) sums[x] += weight * src[x];
        }
        const auto offset = std::size_t(y) * std::size_t(w);
        for (int x = 0; x < w; ++x) a[offset + x] = float(sums[x]);
    }
}

}  // namespace

PlanarBuffer near_clip_detail(const SdrImage& sdr, const ClipFillOptions& opt) {
    const int h = sdr.height(), w = sdr.width();
    if (h <= 0 || w <= 0 || !(opt.detail_gain > 0.0) || opt.detail_gain == 1.0 || !(opt.detail_sigma_px > 0.0)) return {};
    PlanarBuffer gain(1, h, w);
    const std::size_t n = std::size_t(h) * std::size_t(w);
    const PlanarBuffer& s = sdr.buffer();
    // The codes' display-linear luma (BT.1886, 2.4), in stops: the structure an SDR's
    // shoulder left, with no inverse's flat top in the way (254 and 255 differ here).
    const float from = float(opt.detail_from), to = float(std::max(opt.detail_to, opt.detail_from + 1e-4));
    std::vector<float> wgt(n), lum(n), wlum(n);
    for_each_index(n, [&](std::size_t i) {
        const float v = std::clamp(kLuma[0] * s.plane(0)[i] + kLuma[1] * s.plane(1)[i] + kLuma[2] * s.plane(2)[i], 0.0f, 1.0f);
        wgt[i] = smooth01((v - from) / (to - from));
        lum[i] = 2.4f * std::log2(std::max(v, 1.0f / 4096.0f));
        wlum[i] = wgt[i] * lum[i];
    });
    // The local mean over the band only (a normalised convolution): a dark figure against
    // the sky must not pull the mean down beside it, or the sky gets a bright rim.
    std::vector<float> low = std::move(wlum), den = wgt;
    gaussian_blur(low, h, w, opt.detail_sigma_px);
    gaussian_blur(den, h, w, opt.detail_sigma_px);
    const float k = float(opt.detail_gain - 1.0), floor = float(std::max(opt.detail_floor_stops, 0.0));
    const float cap = float(std::max(opt.detail_max_stops, 0.0));
    float* g = gain.plane(0);
    for_each_index(n, [&](std::size_t i) {
        if (wgt[i] <= 0.0f || den[i] <= 1e-3f) return;
        const float hp = lum[i] - low[i] / den[i];
        const float mag = std::max(std::abs(hp) - floor, 0.0f);   // the noise floor, softly
        if (mag <= 0.0f) return;
        g[i] = std::clamp(wgt[i] * k * std::copysign(mag, hp), -cap, cap);
    });
    return gain;
}

namespace {
// 0, 1 or 2: the smallest of r, g, b (the first on a tie).
int lowest_channel(const float v[3]) noexcept { return v[0] <= v[1] && v[0] <= v[2] ? 0 : (v[1] <= v[2] ? 1 : 2); }
}  // namespace

// A lossy source's codes as the fill reads them (smooth_px > 0): the chroma
// (Rec.709 Cb, Cr) over smooth_px, where JPEG's 4:2:0 and its quantiser put
// most of their noise and where the fill reads hue from. Luma, and with it
// the structure, is kept per pixel. Off: the frame itself.
SdrImage lossy_denoised(const SdrImage& sdr, const ClipFillOptions& opt) {
    if (!(opt.smooth_px > 0.0)) return sdr;
    const int h = sdr.height(), w = sdr.width();
    const std::size_t n = std::size_t(h) * std::size_t(w);
    const PlanarBuffer& s = sdr.buffer();
    std::vector<float> y(n), cb(n), cr(n);
    for_each_index(n, [&](std::size_t i) {
        const float r = s.plane(0)[i], g = s.plane(1)[i], b = s.plane(2)[i];
        y[i] = kLuma[0] * r + kLuma[1] * g + kLuma[2] * b;
        cb[i] = b - y[i];
        cr[i] = r - y[i];
    });
    gaussian_blur(cb, h, w, opt.smooth_px);
    gaussian_blur(cr, h, w, opt.smooth_px);
    PlanarBuffer out(3, h, w);
    for_each_index(n, [&](std::size_t i) {
        float r = y[i] + cr[i], b = y[i] + cb[i];
        float g = (y[i] - kLuma[0] * r - kLuma[2] * b) / kLuma[1];
        // 1.5 (09V's specks, reports/specks_09v_bisect.md): where the smoothed chroma takes a channel past 1 (or
        // under 0) and clamping it alone would leave the pixel a lowest channel its own codes do not have, the
        // whole chroma comes down towards the pixel's luma until it fits instead (hue and luma kept). A near-white
        // with red a little under the clip, beside a lavender sky, took the sky's chroma: red and blue ran past 1
        // and, clamped alone, left green lowest, purple, which the fill carried above the clip. Where the clamp
        // keeps the pixel's own lowest channel (a flame whose clipped red runs over), it stays: there the overflow
        // is the codec's noise on a channel the fill rebuilds anyway, and the smoothing keeps green and blue calm.
        const float yy = std::clamp(y[i], 0.0f, 1.0f);
        float t = 1.0f;
        for (const float c : {r, g, b}) {
            if (c > 1.0f) t = std::min(t, (1.0f - yy) / (c - yy));
            else if (c < 0.0f) t = std::min(t, yy / (yy - c));
        }
        if (t < 1.0f) {
            const float own[3] = {s.plane(0)[i], s.plane(1)[i], s.plane(2)[i]};
            const float clamped[3] = {std::clamp(r, 0.0f, 1.0f), std::clamp(g, 0.0f, 1.0f), std::clamp(b, 0.0f, 1.0f)};
            if (lowest_channel(clamped) != lowest_channel(own)) {
                r = yy + t * (r - yy);
                g = yy + t * (g - yy);
                b = yy + t * (b - yy);
            }
        }
        out.plane(0)[i] = std::clamp(r, 0.0f, 1.0f);
        out.plane(1)[i] = std::clamp(g, 0.0f, 1.0f);
        out.plane(2)[i] = std::clamp(b, 0.0f, 1.0f);
    });
    return SdrImage(std::move(out));
}

ClipFillOptions clip_fill_options_1_2_6(ClipFillOptions o) {
    o.partial_outlier_stops = 0.0;
    o.chroma_from_stops = o.chroma_to_stops = 0.0;
    o.near_white_lift_share = 0.0;
    o.near_white_hue_from = o.near_white_hue_to = 0.0;
    return o;
}

ClipFillOptions lossy_source_clip_options(ClipFillOptions o) {
    o.smooth_px = 2.0;          // about a quarter of a JPEG block either way
    o.max_partial_ev = 1.5;     // was 4: fire and tungsten run to white with level
    o.soft_code = 0.94;         // 240: compression noise of a few codes stays inside the feather
    o.hue_order = true;         // clipped channels keep the neighbours' ratio
    return o;
}

bool is_lossy_still_path(const std::string& path) {
    const auto dot = path.find_last_of('.');
    const auto sep = path.find_last_of("/\\");
    if (dot == std::string::npos || (sep != std::string::npos && dot < sep)) return false;
    std::string ext = path.substr(dot + 1);
    for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    for (const char* e : {"jpg", "jpeg", "jpe", "jfif", "webp", "avif", "heic", "heif"})
        if (ext == e) return true;
    return false;
}

bool is_lossy_video_codec(const std::string& codec_name) {
    std::string c = codec_name;
    for (char& ch : c) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    bool lossy = false;
    for (const char* k : {"h264", "hevc", "h265", "vp8", "vp9", "av1", "mpeg2video", "mpeg1video", "mpeg4", "msmpeg4v3",
                          "mjpeg", "wmv1", "wmv2", "wmv3", "vc1", "theora"})
        if (c == k) lossy = true;
    return lossy;
}

bool is_lossy_video(const std::string& codec_name, const std::string& pix_fmt) {
    if (!is_lossy_video_codec(codec_name)) return false;
    // 8 bits unless the pixel format says 9 to 16 (yuv420p10le, p010le, yuv422p12, gbrp16le, rgb48…);
    // nv12 / nv21 / nv16 / nv24 are 8-bit (their digits are the layout).
    for (const char* deep : {"p9", "p10", "p12", "p14", "p16", "p010", "p016", "p210", "p216", "p410", "p416", "rgb48", "rgba64",
                             "bgr48", "bgra64", "x2rgb10", "x2bgr10", "y210", "y212", "v210", "nv20", "xv30", "xv36"})
        if (pix_fmt.find(deep) != std::string::npos) return false;
    return true;
}

ClipFill reconstruct_clipped(const SdrImage& sdr, float corpus_ev, const ClipFillOptions& opt) {
    const int h = sdr.height(), w = sdr.width();
    if (!opt.enabled || h <= 0 || w <= 0) return {};
    // The box around everything clipped, kMargin wider: the fill runs there.
    const float soft = float(opt.soft_code), hard = float(std::max(opt.clip_code, opt.soft_code + 1e-4));
    const PlanarBuffer& s = sdr.buffer();
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
            if (clip_weight(s.plane(0)[i], soft, hard) > 0.0f || clip_weight(s.plane(1)[i], soft, hard) > 0.0f ||
                clip_weight(s.plane(2)[i], soft, hard) > 0.0f) {
                x0 = std::min(x0, x);
                x1 = std::max(x1, x);
                y0 = std::min(y0, y);
                y1 = std::max(y1, y);
            }
        }
    if (x1 < 0) return {};   // nothing reaches soft_code
    x0 = std::max(0, x0 - kMargin);
    y0 = std::max(0, y0 - kMargin);
    x1 = std::min(w - 1, x1 + kMargin);
    y1 = std::min(h - 1, y1 + kMargin);
    const FrameRef frame{std::size_t(h) * std::size_t(w), x0, y0, w, h};
    const bool whole = x0 == 0 && y0 == 0 && x1 == w - 1 && y1 == h - 1;
    // Clipping is classified from the frame's own codes; the denoised copy is only estimated from.
    if (whole) return reconstruct_crop(opt.smooth_px > 0.0 ? lossy_denoised(sdr, opt) : sdr, corpus_ev, opt, frame, &s);

    const int ch = y1 - y0 + 1, cw = x1 - x0 + 1;
    const SdrImage crop(s.crop(y0, x0, ch, cw));
    ClipFill part = reconstruct_crop(lossy_denoised(crop, opt), corpus_ev, opt, frame, &crop.buffer());
    ClipFill out;
    out.partial_pct = part.partial_pct;
    out.full_pct = part.full_pct;
    out.regions = std::move(part.regions);
    for (auto& r : out.regions) {
        r.x += x0;
        r.y += y0;
    }
    out.gain_log2 = PlanarBuffer(3, h, w);
    for (int c = 0; c < 3; ++c)
        for (int y = 0; y < ch; ++y)
            std::copy_n(part.gain_log2.plane(c) + std::size_t(y) * std::size_t(cw), cw,
                        out.gain_log2.plane(c) + std::size_t(y + y0) * std::size_t(w) + std::size_t(x0));
    return out;
}

Fields clip_fill_fields(const SdrImage& sdr, const ModelConstants& model, const ClipFillOptions& options,
                        ClipFill* detail) {
    const int h = sdr.height(), w = sdr.width();
    Fields f = analytic_fields(h, w);
    ClipFill fill = reconstruct_clipped(sdr, model.corpus_ev, options);
    // Stage 4 over the fill (signed, the same on every channel); nothing when it is off.
    const PlanarBuffer det = near_clip_detail(sdr, options);
    const bool detailed = !det.empty();
    if (!fill.gain_log2.empty() || detailed) {
        const std::size_t n = std::size_t(h) * std::size_t(w);
        const PlanarBuffer& s = sdr.buffer();
        const bool filled = !fill.gain_log2.empty();
        float* hl = f.highlight.plane(0);
        if (!options.legacy_residual) f.gain = PlanarBuffer(3, h, w);   // 1.5: the gain, applied by composite()
        const float ls = model.log_scale;
        std::atomic<std::size_t> moved{0};
        for_each_index(n, [&](std::size_t i) {
            float code[3], gain[3];
            for (int c = 0; c < 3; ++c) code[c] = std::clamp(s.plane(c)[i], 0.0f, 1.0f);
            const float d = detailed ? det.plane(0)[i] : 0.0f;
            bool changed = false;
            for (int c = 0; c < 3; ++c) {
                gain[c] = (filled ? fill.gain_log2.plane(c)[i] : 0.0f) + d;
                changed = changed || gain[c] != 0.0f;
            }
            if (!changed) return;
            if (d != 0.0f) moved.fetch_add(1, std::memory_order_relaxed);
            // composite()'s gate under the defaults (mode All, strength 1, an
            // analytic frame's shadow weight of 1), divided back out.
            const float y = 0.2126f * code[0] + 0.7152f * code[1] + 0.0722f * code[2];
            const float gate = std::max({sigmoidf((y - 0.82f) * 24.0f), sigmoidf((0.10f - y) * 24.0f), 1e-6f});
            for (int c = 0; c < 3; ++c) {
                const float g = gain[c];
                if (g == 0.0f) continue;
                // 1.5 (3 Dec 2026): the gain, over composite()'s gate (multiplied back there). Before, a residual
                // log1p(base 2^g ls) - log1p(base ls) against this fill's own baseline (baseline_value), which
                // composite() added to the Source curve's baseline: exact only on the corpus inverse.
                if (options.legacy_residual) {
                    const float base = baseline_value(code[c], model.corpus_ev);
                    f.residual.plane(c)[i] = (std::log1p(base * std::exp2(g) * ls) - std::log1p(base * ls)) / gate;
                } else {
                    f.gain.plane(c)[i] = g / gate;
                }
            }
            hl[i] = 1.0f;
        });
        fill.detail_pct = 100.0 * double(moved.load()) / double(n);
    }
    if (detail) *detail = std::move(fill);
    return f;
}

}  // namespace rudra
