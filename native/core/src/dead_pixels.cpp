#include "rudra/core/dead_pixels.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <nlohmann/json.hpp>
#include <unordered_map>
#include <unordered_set>

#include "parallel.hpp"

namespace rudra {
namespace {

// The rings: the 16 pixels two away (the border of the 5 x 5 square), which a spot up to 3 x 3 does not reach (a
// photosite through the debayer, two broken photosites side by side), and the 24 three away (the 7 x 7 border), for the
// 5 x 5 spot a web codec makes of one (4:2:0 chroma at half size, then its transform).
constexpr int kRing = 16, kRing3 = 24;
struct RingOffsets {
    int dx[kRing3], dy[kRing3];
};
constexpr RingOffsets ring_at(int r) {
    RingOffsets o{};
    int k = 0;
    for (int dy = -r; dy <= r; ++dy)
        for (int dx = -r; dx <= r; ++dx)
            if (dx == -r || dx == r || dy == -r || dy == r) o.dx[k] = dx, o.dy[k] = dy, ++k;
    return o;
}
constexpr RingOffsets kRing2Off = ring_at(2), kRing3Off = ring_at(3);
constexpr int kDx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
constexpr int kDy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
constexpr float kSharpStep = 0.14f;   // the sharp test's step, codes (the 4 Dec finder's)
constexpr std::ptrdiff_t kMaxStillSpots = 32;   // more doubted spots than this in still parts: the sharp test only

// Per channel c, four bits at c * 4: could show it above, stood above, could show it below, stood below.
enum : unsigned { kUpTest = 1, kUpHit = 2, kDnTest = 4, kDnHit = 8 };
constexpr int kMaxFrames = 250;
constexpr float kResidScale = 128.f;   // resid_ is kept in 1/128 of a code (int16 holds 250 frames of +-1)
constexpr std::size_t kSmallFrames = 32;   // quarter-size frames kept for still_at()

inline int bit_of(int dx, int dy) { return (dy + 3) * 7 + (dx + 3); }

// The noise of each channel as a function of its level, this frame: the residual against four ring pixels (every
// third pixel of every third row), its median absolute value in 32 bins of level, scaled to a standard deviation.
// Grain, a camera's noise in its shadows and a codec's mosquitoes all raise it, and the finder asks a fault to stand
// clear of it: a pixel of noise is as often above its ring as below, and a dark area's noise clips at black.
constexpr int kNoiseBins = 32;
struct NoiseTable {
    float sigma[3][kNoiseBins] = {};
    float at(int c, float level) const { return sigma[c][std::clamp(int(level * kNoiseBins), 0, kNoiseBins - 1)]; }
};

NoiseTable noise_table(const PlanarBuffer& rgb) {
    NoiseTable t;
    const int w = rgb.width(), h = rgb.height();
    std::vector<float> bins[kNoiseBins];
    for (int c = 0; c < 3; ++c) {
        for (auto& b : bins) b.clear();
        const float* q = rgb.plane(c);
        for (int y = 2; y < h - 2; y += 3)
            for (int x = 2; x < w - 2; x += 3) {
                const std::size_t i = std::size_t(y) * w + x;
                const float m4 = 0.25f * (q[i - 2] + q[i + 2] + q[i - 2 * w] + q[i + 2 * w]);
                bins[std::clamp(int(m4 * kNoiseBins), 0, kNoiseBins - 1)].push_back(std::fabs(q[i] - m4));
            }
        std::vector<float> all;
        for (auto& b : bins) all.insert(all.end(), b.begin(), b.end());
        float overall = 0.f;
        if (!all.empty()) {
            const auto at = all.begin() + std::ptrdiff_t(all.size() * 9 / 10);
            std::nth_element(all.begin(), at, all.end());
            overall = *at;
        }
        for (int k = 0; k < kNoiseBins; ++k) {
            auto& b = bins[k];
            float p90 = overall;
            if (b.size() >= 64) {
                const auto at = b.begin() + std::ptrdiff_t(b.size() * 9 / 10);
                std::nth_element(b.begin(), at, b.end());
                p90 = *at;
            }
            // The 90th percentile of |residual| is 1.645 sigma for Gaussian noise; it also sees the long tail of a dark
            // area's noise, which clips at black (a median would not). The residual against a 4-mean has 1.25x the
            // variance of the pixel's own noise.
            t.sigma[c][k] = p90 / 1.645f / 1.118f;
        }
    }
    return t;
}

// Every pixel, with inward samples at the border: fn(index, flags, d[3]) on the worker that owns its row, `d` being the
// pixel minus its ring's median per channel (minus the mean of four ring pixels where it is plainly not a fault).
template <class Fn>
void scan_frame(const PlanarBuffer& rgb, const DeadPixelOptions& o, Fn&& fn) {
    const int w = rgb.width(), h = rgb.height();
    if (rgb.channels() < 3 || w < 7 || h < 7) return;
    const float* p[3] = {rgb.plane(0), rgb.plane(1), rgb.plane(2)};
    std::ptrdiff_t ring2[kRing], ring3[kRing3];
    for (int k = 0; k < kRing; ++k) ring2[k] = std::ptrdiff_t(kRing2Off.dy[k]) * w + kRing2Off.dx[k];
    for (int k = 0; k < kRing3; ++k) ring3[k] = std::ptrdiff_t(kRing3Off.dy[k]) * w + kRing3Off.dx[k];
    const float quick = 0.5f * o.floor;
    const NoiseTable noise = noise_table(rgb);
    const std::size_t rows = std::size_t(h);
    detail::parallel_chunks(rows, detail::worker_count(rows * std::size_t(w), 1 << 18), [&](int, std::size_t r0, std::size_t r1) {
        float v[kRing3];
        for (std::size_t r = r0; r < r1; ++r) {
            const int y = int(r);
            for (int x = 0; x < w; ++x) {
                const bool edge = x < 3 || y < 3 || x >= w - 3 || y >= h - 3;
                // Reflect the offset inward, never the centre pixel into its own reference ring.
                const auto sample = [=](const float* plane, int dx, int dy) {
                    const int xx = x + dx < 0 || x + dx >= w ? x - dx : x + dx;
                    const int yy = y + dy < 0 || y + dy >= h ? y - dy : y + dy;
                    return plane[std::size_t(yy) * w + xx];
                };
                const std::size_t i = std::size_t(y) * w + x;
                unsigned flags = 0, sharp = 0;
                float d[3];
                for (int c = 0; c < 3; ++c) {
                    const float* q = p[c];
                    const float px = q[i];
                    float med = edge ? px : 0.25f * (q[i - 2] + q[i + 2] + q[i - 2 * w] + q[i + 2 * w]);
                    float need = o.floor;
                    const bool full = edge || std::fabs(px - med) >= quick;
                    if (full) {
                        for (int k = 0; k < kRing; ++k) v[k] = edge ? sample(q, kRing2Off.dx[k], kRing2Off.dy[k])
                                                                  : q[std::ptrdiff_t(i) + ring2[k]];
                        std::sort(v, v + kRing);
                        med = 0.5f * (v[7] + v[8]);
                        need = std::max({o.floor, o.spread * (v[11] - v[4]), o.noise * noise.at(c, med)});
                        // Not clear of the near ring, but more than halfway: the far ring, past a spot of up to 5 x 5.
                        const float dd = px - med;
                        if (std::fabs(dd) < need && std::fabs(dd) >= 0.5f * need) {
                            for (int k = 0; k < kRing3; ++k) v[k] = edge ? sample(q, kRing3Off.dx[k], kRing3Off.dy[k])
                                                                  : q[std::ptrdiff_t(i) + ring3[k]];
                            std::sort(v, v + kRing3);
                            const float med3 = 0.5f * (v[11] + v[12]);
                            const float need3 = std::max({o.floor, o.spread * (v[17] - v[6]), o.noise * noise.at(c, med3)});
                            if (std::fabs(px - med3) >= need3) med = med3, need = need3;
                        }
                    }
                    d[c] = px - med;
                    // Whether this frame could show a fault here: up needs room above the surroundings, down needs
                    // enough light to fall from (a black photosite in black, or a hot one in white, cannot be seen).
                    const bool up_test = med + need <= 1.0f;
                    const bool dn_test = med >= std::max(0.06f, need);
                    unsigned f = 0;
                    if (up_test) {
                        f |= kUpTest;
                        if (full && d[c] >= need) f |= kUpHit;
                    }
                    if (dn_test) {
                        f |= kDnTest;
                        if (full && d[c] <= -need && px <= 0.6f * med) f |= kDnHit;
                    }
                    flags |= f << (c * 4);
                    // The sharp test (the 4 Dec finder's): one pixel far from its 8 neighbours, which barely differ
                    // among themselves. It misses a fault the debayer or a codec spread, but in a shot that does not
                    // move it keeps the scene's small lights out (DeadPixelFinder::result's second pass).
                    if (full && (f & (kUpHit | kDnHit))) {
                        float v8[8];
                        for (int k = 0; k < 8; ++k) v8[k] = edge ? sample(q, kDx[k], kDy[k]) : q[std::ptrdiff_t(i) + std::ptrdiff_t(kDy[k]) * w + kDx[k]];
                        std::sort(v8, v8 + 8);
                        const float med8 = 0.5f * (v8[3] + v8[4]), range8 = v8[6] - v8[1], d8 = px - med8;
                        const float need8 = d8 > 0 ? kSharpStep : std::max(0.08f, std::min(kSharpStep, 0.75f * med8));
                        if (std::fabs(d8) >= need8 && std::fabs(d8) >= 2.f * range8) sharp |= (d8 > 0 ? 1u : 8u) << c;
                    }
                }
                fn(i, flags, sharp, d);
            }
        }
    });
}

inline bool any_hit(unsigned flags) { return (flags & 0xAAAu) != 0; }

inline DeadPixelKind frame_kind(unsigned flags) {
    int up = 0, dn = 0;
    for (int c = 0; c < 3; ++c) up += (flags >> (c * 4)) & kUpHit ? 1 : 0, dn += (flags >> (c * 4)) & kDnHit ? 1 : 0;
    if (up == 3) return DeadPixelKind::Hot;
    if (up == 0 && dn > 0) return DeadPixelKind::Dead;
    return DeadPixelKind::Stuck;
}

// The mean of 8 x 8 blocks of luma (Rec.709 weights).
std::vector<float> block_means(const PlanarBuffer& rgb) {
    const int w = rgb.width(), h = rgb.height(), bw = w / 8, bh = h / 8;
    std::vector<float> out(std::size_t(std::max(0, bw)) * std::max(0, bh), 0.f);
    for (int by = 0; by < bh; ++by)
        for (int bx = 0; bx < bw; ++bx) {
            float s = 0;
            for (int y = by * 8; y < by * 8 + 8; ++y)
                for (int x = bx * 8; x < bx * 8 + 8; ++x)
                    s += 0.2126f * rgb.at(0, y, x) + 0.7152f * rgb.at(1, y, x) + 0.0722f * rgb.at(2, y, x);
            out[std::size_t(by) * bw + bx] = s / 64.f;
        }
    return out;
}

// Luma (Rec.709 weights) at a quarter of the size, 4 x 4 means: what still_at() reads.
std::vector<float> quarter_luma(const PlanarBuffer& rgb) {
    const int w = rgb.width() / 4, h = rgb.height() / 4;
    std::vector<float> out(std::size_t(std::max(0, w)) * std::max(0, h), 0.f);
    for (int y = 0; y < h * 4; ++y)
        for (int x = 0; x < w * 4; ++x)
            out[std::size_t(y / 4) * w + x / 4] +=
                (0.2126f * rgb.at(0, y, x) + 0.7152f * rgb.at(1, y, x) + 0.0722f * rgb.at(2, y, x)) / 16.f;
    return out;
}

}  // namespace

int DeadPixel::spot_pixels() const noexcept { return std::popcount(mask & kDeadPixelMaskAll); }

const char* dead_pixel_kind_name(DeadPixelKind k) noexcept {
    switch (k) {
        case DeadPixelKind::Hot: return "Hot pixel";
        case DeadPixelKind::Stuck: return "Stuck pixel";
        case DeadPixelKind::Dead: return "Dead pixel";
    }
    return "Pixel";
}

const char* dead_pixel_doubt_text(DeadPixelDoubt d) noexcept {
    switch (d) {
        case DeadPixelDoubt::StillArea: return "Its surroundings do not move: it could be a small light in the scene";
        case DeadPixelDoubt::Review: return "Check this spot across the shot before fixing it";
        case DeadPixelDoubt::Group: return "One of a group: it could be lights in the scene";
        default: return "";
    }
}

std::vector<std::uint8_t> dead_pixel_candidates(const PlanarBuffer& rgb, const DeadPixelOptions& o) {
    const int w = rgb.width(), h = rgb.height();
    std::vector<std::uint8_t> out(std::size_t(std::max(0, w)) * std::size_t(std::max(0, h)), 0);
    scan_frame(rgb, o, [&](std::size_t i, unsigned flags, unsigned, const float*) {
        if (!(flags & 0x555u)) return;   // no channel could show a fault here
        out[i] = any_hit(flags) ? std::uint8_t(kDeadPixelTested + 1 + int(frame_kind(flags))) : kDeadPixelTested;
    });
    return out;
}

bool DeadPixelFinder::add(const PlanarBuffer& rgb) {
    if (rgb.channels() < 3 || rgb.width() < 7 || rgb.height() < 7 || frames_ >= kMaxFrames) return false;
    const std::size_t n = std::size_t(rgb.width()) * rgb.height();
    if (frames_ == 0) {
        w_ = rgb.width(), h_ = rgb.height();
        for (auto* v : {&up_hit_, &up_test_, &dn_hit_, &dn_test_, &up_sharp_, &dn_sharp_}) v->assign(n * 3, 0);
        resid_.assign(n * 3, 0);
        shown_.assign(n * 3, 0);
        shown_n_.assign(n, 0);
        motion_.clear();
        blocks_prev_.clear();
        small_.clear();
    } else if (rgb.width() != w_ || rgb.height() != h_) {
        return false;
    }
    const float* p[3] = {rgb.plane(0), rgb.plane(1), rgb.plane(2)};
    scan_frame(rgb, o_, [&](std::size_t i, unsigned flags, unsigned sharp, const float* d) {
        for (int c = 0; c < 3; ++c) {
            const unsigned f = flags >> (c * 4);
            const std::size_t k = i * 3 + std::size_t(c);
            if (f & kUpTest) ++up_test_[k];
            if (f & kUpHit) ++up_hit_[k];
            if (f & kDnTest) ++dn_test_[k];
            if (f & kDnHit) ++dn_hit_[k];
            if (sharp >> c & 1u) ++up_sharp_[k];
            if (sharp >> (3 + c) & 1u) ++dn_sharp_[k];
            resid_[k] = std::int16_t(std::clamp(int(resid_[k]) + int(std::lround(d[c] * kResidScale)), -32767, 32767));
        }
        if (any_hit(flags)) {
            for (int c = 0; c < 3; ++c) {
                auto& s = shown_[i * 3 + std::size_t(c)];
                s = std::uint16_t(std::min(65535, int(s) + int(std::lround(std::clamp(p[c][i], 0.f, 1.f) * 255.f))));
            }
            ++shown_n_[i];
        }
    });
    auto blocks = block_means(rgb);
    if (!blocks_prev_.empty() && blocks_prev_.size() == blocks.size() && !blocks.empty()) {
        double s = 0;
        for (std::size_t i = 0; i < blocks.size(); ++i) s += std::fabs(blocks[i] - blocks_prev_[i]);
        motion_.push_back(float(s / double(blocks.size())));
    }
    blocks_prev_ = std::move(blocks);
    if (small_.size() < kSmallFrames) small_.push_back(quarter_luma(rgb));
    ++frames_;
    return true;
}

bool DeadPixelFinder::still_at(int x, int y) const {
    // The 9 x 9 quarter-size pixels around it (36 x 36 of the frame's), less the 3 x 3 in the middle (the spot): how
    // much they change over the frames read against how much they vary across the window. A part of the picture that
    // moves changes about as much as its own texture (0.45 or more for 95 % of the faults planted in moving footage);
    // one that stays put (a dashboard in a moving car, the far end of a tunnel the camera flies down) changes far less.
    // Too flat to tell: the whole shot's motion decides.
    const int w = w_ / 4, h = h_ / 4, cx = x / 4, cy = y / 4;
    const int n = int(small_.size());
    if (n < 2 || cx < 4 || cy < 4 || cx + 4 >= w || cy + 4 >= h) return scene_still();
    double t = 0, s = 0;
    int cells = 0;
    for (int dy = -4; dy <= 4; ++dy)
        for (int dx = -4; dx <= 4; ++dx) {
            if (std::abs(dx) <= 1 && std::abs(dy) <= 1) continue;
            const std::size_t i = std::size_t(cy + dy) * w + (cx + dx);
            double m = 0, q = 0;
            for (const auto& f : small_) m += f[i], q += double(f[i]) * f[i];
            m /= n;
            t += std::sqrt(std::max(0.0, q / n - m * m));
            ++cells;
        }
    t /= cells;
    double mm = 0, mq = 0;   // the window's mean over the frames: a smooth gradient that slides moves it as a whole
    for (const auto& f : small_) {
        double m = 0, q = 0;
        for (int dy = -4; dy <= 4; ++dy)
            for (int dx = -4; dx <= 4; ++dx) {
                if (std::abs(dx) <= 1 && std::abs(dy) <= 1) continue;
                const float v = f[std::size_t(cy + dy) * w + (cx + dx)];
                m += v, q += double(v) * v;
            }
        m /= cells;
        s += std::sqrt(std::max(0.0, q / cells - m * m));
        mm += m, mq += m * m;
    }
    s /= n;
    mm /= n;
    const double tdc = std::sqrt(std::max(0.0, mq / n - mm * mm));
    // A sky's gradient under a slow pan changes little against its own spread, but it changes all together (the
    // window's mean moves with it), where grain or a codec's noise in a still picture does not: that is motion too.
    if (tdc >= 0.5 * t && t >= 0.002) return false;
    if (s < o_.flat_window) return scene_still();
    return t < o_.still_ratio * s;
}

double DeadPixelFinder::scene_motion() const noexcept {
    if (motion_.empty()) return 0.0;
    std::vector<float> m = motion_;
    std::nth_element(m.begin(), m.begin() + std::ptrdiff_t(m.size() / 2), m.end());
    return m[m.size() / 2];
}

std::vector<DeadPixel> DeadPixelFinder::result() const {
    crowded_ = false;
    if (frames_ < std::max(1, o_.min_frames)) return {};
    auto out = spots(false);
    const auto still = std::count_if(out.begin(), out.end(), [](const DeadPixel& d) { return d.doubt == DeadPixelDoubt::StillArea; });
    if (crowded_ || scene_still() || still > kMaxStillSpots) {
        // A shot that does not move, or so many spots staying put that the scene must (a locked-off shot, a dashboard):
        // only the pixel-sharp ones, as the 4 Dec finder kept, each doubted. Still too many: the finder cannot tell, and
        // says so (crowded()).
        crowded_ = false;
        out = spots(true);
        // Limit the review list for locked cameras without discarding all
        // evidence when a textured scene contains many persistent peaks.
        constexpr std::size_t review_limit = 64;
        if (scene_still() && out.size() > review_limit) {
            auto strength = [&](const DeadPixel& d) {
                const auto k = (std::size_t(d.y) * w_ + d.x) * 3;
                return std::max({std::abs(int(resid_[k])), std::abs(int(resid_[k + 1])), std::abs(int(resid_[k + 2]))});
            };
            std::stable_sort(out.begin(), out.end(), [&](const DeadPixel& a, const DeadPixel& b) {
                return strength(a) > strength(b);
            });
            out.resize(review_limit);
            crowded_ = true;
        }
        for (auto& d : out) d.doubt = DeadPixelDoubt::StillArea;
    }
    return out;
}

std::vector<DeadPixel> DeadPixelFinder::spots(bool sharp_only) const {
    std::vector<DeadPixel> out;
    const auto& up_hit = sharp_only ? up_sharp_ : up_hit_;
    const auto& dn_hit = sharp_only ? dn_sharp_ : dn_hit_;
    const int need_frames = std::max(1, o_.min_frames);
    // It must have been visible in at least half the frames read (and min_frames): over a few frames, noise lines up.
    const int need_tested = std::max(need_frames, int(std::ceil(o_.min_shown * frames_ - 1e-9)));
    auto steady = [&](std::uint8_t hit, std::uint8_t test) {
        return test >= need_tested && hit >= need_frames && hit >= int(std::ceil(o_.share * test - 1e-9));
    };
    // Each pixel: which channels stood above (bits 0-2) and below (bits 4-6) in (nearly) every frame that could show it.
    // Compression can hide a persistent defect in a few samples. Admit these
    // candidates for review only, with consistent polarity and sustained contrast.
    auto sustained = [&](int hit, int tested, std::size_t k, int sign) {
        return frames_ >= 8 && tested >= need_tested && hit * 4 >= 3 * frames_ &&
               sign * float(resid_[k]) >= kResidScale * frames_ * o_.floor;
    };
    auto steady_bits = [&](std::size_t i) {
        unsigned b = 0;
        for (int c = 0; c < 3; ++c) {
            const std::size_t k = i * 3 + std::size_t(c);
            // A fault never goes the other way: a hot photosite is not darker than its ring in another frame.
            const int other_ok = frames_ / 10;
            if ((steady(up_hit[k], up_test_[k]) || sustained(up_hit[k], up_test_[k], k, 1)) && dn_hit_[k] <= other_ok) b |= 1u << c;
            if ((steady(dn_hit[k], dn_test_[k]) || sustained(dn_hit[k], dn_test_[k], k, -1)) && up_hit_[k] <= other_ok) b |= 16u << c;
        }
        return b;
    };
    std::unordered_map<std::size_t, unsigned> core;
    const std::size_t n = std::size_t(w_) * h_;
    for (std::size_t i = 0; i < n; ++i) {
        if (!shown_n_[i] || shown_n_[i] < need_frames) continue;
        const unsigned b = steady_bits(i);
        if (!b) continue;   // (a stuck red pixel on grey is above in red and below in green and blue: both count)
        core.emplace(i, b);
        if (core.size() > 64 * o_.max_pixels) {   // a noisy or textured shot, not a sensor's photosites
            crowded_ = true;
            return {};
        }
    }
    auto mean_resid = [&](std::size_t i, int c) { return float(resid_[i * 3 + std::size_t(c)]) / (kResidScale * float(frames_)); };
    auto strength = [&](std::size_t i) {
        float s = 0;
        for (int c = 0; c < 3; ++c) s = std::max(s, std::fabs(mean_resid(i, c)));
        return s;
    };
    // Spots: the steady pixels that touch (8 neighbours).
    std::unordered_set<std::size_t> seen;
    std::vector<std::size_t> spot, stack;
    std::vector<std::size_t> keys;
    keys.reserve(core.size());
    for (const auto& kv : core) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());
    for (std::size_t start : keys) {
        if (seen.count(start)) continue;
        spot.clear(), stack.assign(1, start);
        seen.insert(start);
        while (!stack.empty()) {
            const std::size_t i = stack.back();
            stack.pop_back();
            spot.push_back(i);
            const int x = int(i % std::size_t(w_)), y = int(i / std::size_t(w_));
            for (int k = 0; k < 8; ++k) {
                const int xx = x + kDx[k], yy = y + kDy[k];
                if (xx < 0 || yy < 0 || xx >= w_ || yy >= h_) continue;
                const std::size_t j = std::size_t(yy) * w_ + xx;
                if (core.count(j) && seen.insert(j).second) stack.push_back(j);
            }
        }
        int x0 = w_, x1 = -1, y0 = h_, y1 = -1;
        std::size_t best = spot.front();
        for (std::size_t i : spot) {
            const int x = int(i % std::size_t(w_)), y = int(i / std::size_t(w_));
            x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
            if (strength(i) > strength(best)) best = i;
        }
        if (x1 - x0 + 1 > o_.max_spot || y1 - y0 + 1 > o_.max_spot) continue;   // a line, a letter, an edge
        const int bx = int(best % std::size_t(w_)), by = int(best / std::size_t(w_));
        DeadPixel d;
        // The anchor: the strongest pixel, moved in so that the whole spot is within three of it.
        d.x = std::clamp(bx, x1 - 3, x0 + 3), d.y = std::clamp(by, y1 - 3, y0 + 3);
        d.mask = 0;
        for (std::size_t i : spot) {
            const int x = int(i % std::size_t(w_)), y = int(i / std::size_t(w_));
            d.mask |= std::uint64_t(1) << bit_of(x - d.x, y - d.y);
        }
        // The halo: a neighbour of the spot that leans the same way as the spot on average over the frames read (the
        // debayer's and the chroma's spread), at least half the code floor and a quarter of the spot's own lean.
        for (std::size_t i : spot) {
            const unsigned b = core.at(i);
            const int x = int(i % std::size_t(w_)), y = int(i / std::size_t(w_));
            for (int k = 0; k < 8; ++k) {
                const int xx = x + kDx[k], yy = y + kDy[k];
                if (xx < 0 || yy < 0 || xx >= w_ || yy >= h_ || std::abs(xx - d.x) > 3 || std::abs(yy - d.y) > 3) continue;
                const std::size_t j = std::size_t(yy) * w_ + xx;
                if (core.count(j)) continue;
                for (int c = 0; c < 3; ++c) {
                    const float s = (b >> c) & 1u ? 1.f : (b >> (4 + c)) & 1u ? -1.f : 0.f;
                    if (s == 0.f) continue;
                    const float mine = s * mean_resid(j, c), spot_lean = s * mean_resid(i, c);
                    if (mine >= std::max(0.5f * o_.floor, 0.25f * spot_lean)) {
                        d.mask |= std::uint64_t(1) << bit_of(xx - d.x, yy - d.y);
                        break;
                    }
                }
            }
        }
        const unsigned b = core.at(best);
        const int up = std::popcount(b & 7u), dn = std::popcount(b >> 4);
        d.kind = up == 3 ? DeadPixelKind::Hot : (up == 0 && dn > 0) ? DeadPixelKind::Dead : DeadPixelKind::Stuck;
        int hits = 0;
        for (int c = 0; c < 3; ++c) hits = std::max({hits, int(up_hit[best * 3 + std::size_t(c)]), int(dn_hit[best * 3 + std::size_t(c)])});
        d.frames = hits;
        const float m = 255.f * float(std::max<int>(1, shown_n_[best]));
        d.r = shown_[best * 3] / m, d.g = shown_[best * 3 + 1] / m, d.b = shown_[best * 3 + 2] / m;
        if (still_at(d.x, d.y)) d.doubt = DeadPixelDoubt::StillArea;
        else {
            // A light can stay at a fixed coordinate even when the rest of the frame moves.
            // Preselect only isolated, consistently sharp defects visible in every sample.
            bool certain = false;
            for (int c = 0; c < 3; ++c) {
                const auto k = best * 3 + c;
                if (up_sharp_[k] == frames_ || dn_sharp_[k] == frames_) certain = true;
            }
            if (!certain || frames_ < 4) d.doubt = DeadPixelDoubt::Review;
        }
        out.push_back(d);
        if (out.size() > o_.max_pixels) {   // a noisy or textured shot (or a still one), not a sensor's photosites
            crowded_ = true;
            return {};
        }
    }
    std::sort(out.begin(), out.end(), [](const DeadPixel& a, const DeadPixel& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
    // A group: two or more others within group_radius (sorted by row, so only the rows near it are looked at).
    for (std::size_t i = 0; i < out.size(); ++i) {
        int near = 0;
        for (std::size_t j = i; j-- > 0 && out[i].y - out[j].y <= o_.group_radius;)
            near += std::abs(out[j].x - out[i].x) <= o_.group_radius;
        for (std::size_t j = i + 1; j < out.size() && out[j].y - out[i].y <= o_.group_radius; ++j)
            near += std::abs(out[j].x - out[i].x) <= o_.group_radius;
        if (near >= 2 && out[i].doubt == DeadPixelDoubt::None) out[i].doubt = DeadPixelDoubt::Group;
    }
    return out;
}

std::optional<DeadPixel> dead_pixel_at(const PlanarBuffer& rgb, int x, int y, int radius) {
    const int w = rgb.width(), h = rgb.height();
    if (rgb.channels() < 3 || w < 5 || h < 5) return std::nullopt;
    // A pixel's lean per channel: itself less the median of the ring two away (edges repeated).
    auto lean = [&](int px, int py, float out[3]) {
        float v[kRing];
        for (int c = 0; c < 3; ++c) {
            for (int k = 0; k < kRing; ++k)
                v[k] = rgb.at(c, std::clamp(py + kRing2Off.dy[k], 0, h - 1), std::clamp(px + kRing2Off.dx[k], 0, w - 1));
            std::sort(v, v + kRing);
            out[c] = rgb.at(c, py, px) - 0.5f * (v[7] + v[8]);
        }
    };
    int bx = -1, by = -1;
    float best = 0.f, bl[3] = {0, 0, 0};
    for (int py = std::max(0, y - radius); py <= std::min(h - 1, y + radius); ++py)
        for (int px = std::max(0, x - radius); px <= std::min(w - 1, x + radius); ++px) {
            float l[3];
            lean(px, py, l);
            const float m = std::max({std::fabs(l[0]), std::fabs(l[1]), std::fabs(l[2])});
            if (m > best) best = m, bx = px, by = py, std::copy(l, l + 3, bl);
        }
    if (bx < 0 || best < 0.05f) return std::nullopt;
    DeadPixel d;
    d.x = bx, d.y = by, d.by_hand = true, d.frames = 0;
    d.r = rgb.at(0, by, bx), d.g = rgb.at(1, by, bx), d.b = rgb.at(2, by, bx);
    int up = 0, dn = 0;
    for (int c = 0; c < 3; ++c) up += bl[c] >= 0.05f, dn += bl[c] <= -0.05f;
    d.kind = up == 3 ? DeadPixelKind::Hot : (up == 0 && dn > 0) ? DeadPixelKind::Dead : DeadPixelKind::Stuck;
    // Its neighbours that lean the same way, at half its lean or more (the debayer's and a codec's spread).
    d.mask = kDeadPixelCentre;
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx) {
            const int px = bx + dx, py = by + dy;
            if ((!dx && !dy) || px < 0 || py < 0 || px >= w || py >= h) continue;
            float l[3];
            lean(px, py, l);
            for (int c = 0; c < 3; ++c)
                if (std::fabs(bl[c]) >= 0.05f && l[c] * bl[c] > 0.f && std::fabs(l[c]) >= 0.5f * std::fabs(bl[c])) {
                    d.mask |= std::uint64_t(1) << bit_of(dx, dy);
                    break;
                }
        }
    return d;
}

int fix_dead_pixels(PlanarBuffer& rgb, std::span<const DeadPixel> pixels, int src_width, int src_height) {
    const int w = rgb.width(), h = rgb.height();
    if (pixels.empty() || rgb.channels() < 3 || w < 3 || h < 3) return 0;
    const double sx = src_width > 0 ? double(w) / src_width : 1.0;
    const double sy = src_height > 0 ? double(h) / src_height : 1.0;
    // For small proxies only replace a residual outlier. A downsampled defect
    // can disappear entirely, so never erase ordinary texture at its location.
    const bool small_proxy = sx < 0.5 || sy < 0.5;
    // Every pixel of every spot, in this frame's pixels.
    std::vector<long long> bad;
    int spots = 0;
    for (const auto& d : pixels) {
        const std::uint64_t mask = (d.mask & kDeadPixelMaskAll) ? (d.mask & kDeadPixelMaskAll) : kDeadPixelCentre;
        bool any = false;
        for (int b = 0; b < kDeadPixelMaskBits; ++b) {
            if (!(mask >> b & 1u)) continue;
            const int ox = d.x + b % 7 - 3, oy = d.y + b / 7 - 3;
            const int x = int(std::floor((ox + 0.5) * sx)), y = int(std::floor((oy + 0.5) * sy));
            if (x < 0 || y < 0 || x >= w || y >= h) continue;
            if (small_proxy) {
                const auto residual = dead_pixel_at(rgb, x, y, 0);
                if (!residual || residual->kind != d.kind) continue;
            }
            bad.push_back((long long)y * w + x);
            any = true;
        }
        spots += any;
    }
    std::sort(bad.begin(), bad.end());
    bad.erase(std::unique(bad.begin(), bad.end()), bad.end());
    auto is_bad = [&](int x, int y) { return std::binary_search(bad.begin(), bad.end(), (long long)y * w + x); };
    // Each from the pixels around it that are in no spot: 5 x 5, or 7 x 7 or 9 x 9 where fewer than 5 are left. Read
    // first, written after, so no fill reads another.
    std::vector<float> fill(bad.size() * 3);
    float v[81];
    for (std::size_t k = 0; k < bad.size(); ++k) {
        const int x = int(bad[k] % w), y = int(bad[k] / w);
        for (int c = 0; c < 3; ++c) {
            int n = 0;
            for (int r = 2; r <= 4 && n < 5; ++r) {
                n = 0;
                for (int yy = y - r; yy <= y + r; ++yy)
                    for (int xx = x - r; xx <= x + r; ++xx)
                        if (xx >= 0 && yy >= 0 && xx < w && yy < h && !is_bad(xx, yy)) v[n++] = rgb.at(c, yy, xx);
            }
            if (n == 0) {
                fill[k * 3 + c] = rgb.at(c, y, x);
                continue;
            }
            std::nth_element(v, v + n / 2, v + n);
            float med = v[n / 2];
            if (n % 2 == 0) med = 0.5f * (med + *std::max_element(v, v + n / 2));
            fill[k * 3 + c] = med;
        }
    }
    for (std::size_t k = 0; k < bad.size(); ++k)
        for (int c = 0; c < 3; ++c) rgb.at(c, int(bad[k] / w), int(bad[k] % w)) = fill[k * 3 + c];
    return spots;
}

std::string dead_pixels_json(std::span<const DeadPixel> pixels) {
    nlohmann::json a = nlohmann::json::array();
    for (const auto& d : pixels) {
        nlohmann::json e = {{"x", d.x}, {"y", d.y}, {"k", int(d.kind)}, {"r", d.r}, {"g", d.g}, {"b", d.b}, {"n", d.frames}};
        if (d.mask != kDeadPixelCentre) e["m"] = d.mask;
        if (d.doubt != DeadPixelDoubt::None) e["d"] = int(d.doubt);
        if (d.by_hand) e["u"] = 1;
        a.push_back(std::move(e));
    }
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
        d.mask = e.value("m", kDeadPixelCentre) & kDeadPixelMaskAll;
        if (!d.mask) d.mask = kDeadPixelCentre;
        d.doubt = DeadPixelDoubt(std::clamp(e.value("d", 0), 0, 3));
        d.by_hand = e.value("u", 0) != 0;
        out.push_back(d);
    }
    return out;
}


std::vector<std::uint8_t> DeadPixelFinder::stood_out_counts() const {
    const std::size_t n = std::size_t(w_) * std::size_t(h_);
    std::vector<std::uint8_t> out;
    if (frames_ == 0 || up_hit_.size() < n * 3) return out;
    out.assign(n, 0);
    for (std::size_t i = 0; i < n; ++i) {
        int best = 0;
        for (int c = 0; c < 3; ++c) best = std::max(best, int(up_hit_[i * 3 + std::size_t(c)]) + int(dn_hit_[i * 3 + std::size_t(c)]));
        out[i] = std::uint8_t(std::min(best, 255));
    }
    return out;
}

void add_dead_pixel_traces(const PlanarBuffer& rgb, std::span<const DeadPixel> spots, std::vector<DeadPixelTrace>& traces,
                           float floor) {
    traces.resize(spots.size());
    const int w = rgb.width(), h = rgb.height();
    if (rgb.channels() < 3 || w < 1 || h < 1) return;
    constexpr int r = kDeadPixelPatch / 2;
    for (std::size_t s = 0; s < spots.size(); ++s) {
        const DeadPixel& d = spots[s];
        DeadPixelTrace& t = traces[s];
        if (t.code.empty())   // the channel it is told by: its brightest (hot, stuck), green for a black one
            t.channel = d.kind == DeadPixelKind::Dead ? 1 : (d.r >= d.g && d.r >= d.b ? 0 : d.g >= d.b ? 1 : 2);
        std::vector<std::uint8_t> patch(std::size_t(kDeadPixelPatch * kDeadPixelPatch * 3));
        for (int py = 0; py < kDeadPixelPatch; ++py)
            for (int px = 0; px < kDeadPixelPatch; ++px) {
                const int x = std::clamp(d.x + px - r, 0, w - 1), y = std::clamp(d.y + py - r, 0, h - 1);
                for (int c = 0; c < 3; ++c)
                    patch[std::size_t((py * kDeadPixelPatch + px) * 3 + c)] =
                        std::uint8_t(std::clamp(int(std::lround(rgb.at(c, y, x) * 255.f)), 0, 255));
            }
        t.patch.push_back(std::move(patch));
        const int x = std::clamp(d.x, 0, w - 1), y = std::clamp(d.y, 0, h - 1);
        const float code = rgb.at(t.channel, y, x);
        float v[kRing];
        int k = 0;
        for (int j = 0; j < kRing; ++j) v[k++] = rgb.at(t.channel, std::clamp(y + kRing2Off.dy[j], 0, h - 1), std::clamp(x + kRing2Off.dx[j], 0, w - 1));
        std::sort(v, v + kRing);
        const float med = 0.5f * (v[7] + v[8]), spread = v[11] - v[4];
        t.code.push_back(code);
        t.ring.push_back(med);
        t.stood.push_back(std::fabs(code - med) >= std::max(floor, 3.f * spread) ? 1 : 0);
    }
}

}  // namespace rudra
