#include "adobe_pixels.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace rudra_adobe {

namespace {
constexpr float kMax16 = 32768.0f;   // PF_MAX_CHAN16
const char* const kRecovery[] = {"all", "highlights", "shadows", "off"};
const char* const kOutputs[] = {"linear_rec2020", "linear_acescg", "pq_rec2020"};
const char* const kRoutes[] = {"analytic", "learned"};
const char* const kLimits[] = {"off", "highlights", "shadows", "both", "band"};

template<class T> T pick(const T* list, int count, int one_based) { return list[std::clamp(one_based, 1, count) - 1]; }

std::string join(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& x : v) s += (s.empty() ? "" : "|") + x;
    return s;
}
float unit(float v) { return std::clamp(std::isfinite(v) ? v : 0.0f, 0.0f, 1.0f); }
}  // namespace

std::size_t bytes_per_pixel(Layout l) {
    switch (l) {
        case Layout::argb8:
        case Layout::bgra8: return 4;
        case Layout::argb16: return 8;
        default: return 16;
    }
}

std::vector<float> to_rgba(const Image& in) {
    std::vector<float> out(std::size_t(in.width) * std::size_t(in.height) * 4);
    for (int y = 0; y < in.height; ++y) {
        const auto* row = static_cast<const unsigned char*>(in.data) + std::ptrdiff_t(y) * in.row_bytes;
        float* o = out.data() + std::size_t(y) * std::size_t(in.width) * 4;
        for (int x = 0; x < in.width; ++x, o += 4) {
            switch (in.layout) {
                case Layout::argb8: {
                    const auto* p = row + std::size_t(x) * 4;
                    o[0] = p[1] / 255.0f, o[1] = p[2] / 255.0f, o[2] = p[3] / 255.0f, o[3] = p[0] / 255.0f;
                    break;
                }
                case Layout::bgra8: {
                    const auto* p = row + std::size_t(x) * 4;
                    o[0] = p[2] / 255.0f, o[1] = p[1] / 255.0f, o[2] = p[0] / 255.0f, o[3] = p[3] / 255.0f;
                    break;
                }
                case Layout::argb16: {
                    std::uint16_t p[4];
                    std::memcpy(p, row + std::size_t(x) * 8, 8);
                    o[0] = p[1] / kMax16, o[1] = p[2] / kMax16, o[2] = p[3] / kMax16, o[3] = p[0] / kMax16;
                    break;
                }
                case Layout::argb32f: {
                    float p[4];
                    std::memcpy(p, row + std::size_t(x) * 16, 16);
                    o[0] = p[1], o[1] = p[2], o[2] = p[3], o[3] = p[0];
                    break;
                }
                case Layout::bgra32f: {
                    float p[4];
                    std::memcpy(p, row + std::size_t(x) * 16, 16);
                    o[0] = p[2], o[1] = p[1], o[2] = p[0], o[3] = p[3];
                    break;
                }
            }
        }
    }
    return out;
}

void from_rgba(const float* rgba, const Image& out) {
    for (int y = 0; y < out.height; ++y) {
        auto* row = static_cast<unsigned char*>(out.data) + std::ptrdiff_t(y) * out.row_bytes;
        const float* s = rgba + std::size_t(y) * std::size_t(out.width) * 4;
        for (int x = 0; x < out.width; ++x, s += 4) {
            switch (out.layout) {
                case Layout::argb8: {
                    auto* p = row + std::size_t(x) * 4;
                    auto q = [](float v) { return static_cast<unsigned char>(std::lround(unit(v) * 255.0f)); };
                    p[0] = q(s[3]), p[1] = q(s[0]), p[2] = q(s[1]), p[3] = q(s[2]);
                    break;
                }
                case Layout::bgra8: {
                    auto* p = row + std::size_t(x) * 4;
                    auto q = [](float v) { return static_cast<unsigned char>(std::lround(unit(v) * 255.0f)); };
                    p[0] = q(s[2]), p[1] = q(s[1]), p[2] = q(s[0]), p[3] = q(s[3]);
                    break;
                }
                case Layout::argb16: {
                    auto q = [](float v) { return static_cast<std::uint16_t>(std::lround(unit(v) * kMax16)); };
                    const std::uint16_t p[4] = {q(s[3]), q(s[0]), q(s[1]), q(s[2])};
                    std::memcpy(row + std::size_t(x) * 8, p, 8);
                    break;
                }
                case Layout::argb32f: {
                    const float p[4] = {s[3], s[0], s[1], s[2]};
                    std::memcpy(row + std::size_t(x) * 16, p, 16);
                    break;
                }
                case Layout::bgra32f: {
                    const float p[4] = {s[2], s[1], s[0], s[3]};
                    std::memcpy(row + std::size_t(x) * 16, p, 16);
                    break;
                }
            }
        }
    }
}

std::string source_menu() { return join(rudra_ofx::source_labels()); }
std::string recovery_menu() { return "All|Highlights|Shadows|Off"; }
std::string output_menu() { return "Linear Rec.2020 (32-bit)|Linear ACEScg (32-bit)|PQ Rec.2020"; }
std::string route_menu() { return "Analytic|Learned ACES 2.0"; }
std::string limit_menu() { return "Off|Highlights|Shadows|Both|Band"; }
std::string alpha_menu() { return "Source alpha|What AI drew"; }

rudra_ofx::Settings settings(const Params& p, const std::string& host_label) {
    rudra_ofx::Settings s;
    const auto ids = rudra_ofx::source_ids();
    const int source = p.source > 0 ? p.source : rudra_ofx::default_source() + 1;
    s.source_curve = ids.at(std::size_t(std::clamp(source, 1, int(ids.size())) - 1));
    s.exposure_ev = std::clamp(p.exposure_ev, -3.0, 3.0);
    s.strength = std::clamp(p.strength, 0.0, 1.0);
    s.recovery_mode = pick(kRecovery, 4, p.recovery);
    s.clip_fill = p.clip_fill;
    s.anchor = p.anchor;
    s.output = pick(kOutputs, 3, p.output);
    s.route = pick(kRoutes, 2, p.route);
    s.limit = pick(kLimits, 5, p.limit);
    s.highlights_from = p.highlights_from;
    s.shadows_below = p.shadows_below;
    s.limit_softness = p.softness;
    s.host_label = host_label;
    return s;
}

rudra_ofx::Outcome render(const Params& p, const std::string& host_label, const Image& in, const Image& out) {
    return render(settings(p, host_label), in, out);
}

rudra_ofx::Outcome render(const rudra_ofx::Settings& s, const Image& in, const Image& out, std::vector<float>* codes) {
    rudra_ofx::Outcome o;
    if (in.width != out.width || in.height != out.height || in.width <= 0 || in.height <= 0) {
        o.error = "RUDRA: input and output sizes differ";
        return o;
    }
    const bool hdr_out = out.layout == Layout::argb32f || out.layout == Layout::bgra32f;
    if (!hdr_out && s.output != "pq_rec2020") {
        o.error = "RUDRA: a linear Output needs 32-bit float (After Effects: Project Settings > Color > 32 bits per "
                  "channel). Choose Output: PQ Rec.2020 for 8 or 16 bits.";
        return o;
    }
    std::vector<float> src = to_rgba(in);
    rudra_ofx::Settings run = s;
    run.flat_top = rudra_ofx::flat_top_below_white(src.data(), std::ptrdiff_t(in.width) * 4, in.width, in.height);
    std::vector<float> dst(src.size());
    o = rudra_ofx::render(run, src.data(), std::ptrdiff_t(in.width) * 4, dst.data(), std::ptrdiff_t(in.width) * 4,
                          in.width, in.height);
    if (o.error.empty()) from_rgba(dst.data(), out);
    if (codes) codes->swap(src);
    return o;
}

}  // namespace rudra_adobe
