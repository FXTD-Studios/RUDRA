#include "rudra/deliver/master.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <cstdlib>
#include <random>
#include <regex>
#include <system_error>

#include <nlohmann/json.hpp>

#include "rudra/core/baseline.hpp"
#include "rudra/core/gamut.hpp"
#include "rudra/core/compare.hpp"
#include "rudra/core/master.hpp"
#include "rudra/core/measure.hpp"
#include "rudra/core/resample.hpp"
#include "rudra/core/view.hpp"
#include "rudra/platform/png8.hpp"
#include "rudra/deliver/exr.hpp"
#include "rudra/deliver/sidecars.hpp"
#include "rudra/platform/hash.hpp"
#include "rudra/platform/pyjson.hpp"

#ifndef RUDRA_VERSION_LABEL
#define RUDRA_VERSION_LABEL "unknown"
#endif
#ifndef RUDRA_BUILD_COMMIT
#define RUDRA_BUILD_COMMIT "unknown"
#endif

namespace rudra {
namespace {

// 10 Dec 2026: a free reflection shape's points as [[x, y], ...] (the window's own frame), and back. A point that is not
// two numbers is dropped; reflection_window_error then refuses a shape left with fewer than 3.
nlohmann::json reflection_points_json(const std::vector<std::array<float, 2>>& pts) {
    nlohmann::json a = nlohmann::json::array();
    for (const auto& p : pts) a.push_back({p[0], p[1]});
    return a;
}
std::vector<std::array<float, 2>> reflection_points_from_json(const nlohmann::json& holder) {
    std::vector<std::array<float, 2>> pts;
    if (!holder.contains("points") || !holder["points"].is_array()) return pts;
    for (const auto& p : holder["points"])
        if (p.is_array() && p.size() == 2 && p[0].is_number() && p[1].is_number()) pts.push_back({p[0].get<float>(), p[1].get<float>()});
    return pts;
}

Result<Primaries> primaries_of(const std::string& s) {
    if (s == "rec709") return Primaries::Rec709;
    if (s == "rec2020") return Primaries::Rec2020;
    if (s == "p3d65") return Primaries::P3D65;
    if (s == "adobe_rgb") return Primaries::AdobeRgb;   // 16 Oct 2026: from a still's ICC profile
    return make_error(ErrorCode::InvalidArgument, "Unknown source space.", s);
}

Result<RecoveryMode> mode_of(const std::string& s) {
    if (s == "all") return RecoveryMode::All;
    if (s == "highlights") return RecoveryMode::Highlights;
    if (s == "shadows") return RecoveryMode::Shadows;
    if (s == "off") return RecoveryMode::Off;
    return make_error(ErrorCode::InvalidArgument, "recovery_mode must be all, highlights, shadows, or off", s);
}

// Python round(x, 1): the correctly rounded decimal, read back.
double py_round1(double x) {
    char b[64];
    std::snprintf(b, sizeof b, "%.1f", x);
    return std::strtod(b, nullptr);
}

// round(x, n) the same way.
double py_round(double x, int n) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", n, x);
    return std::strtod(b, nullptr);
}

// The reconstruction region as JSON (spec revision 2), in field order.
nlohmann::json region_to_json(const ReconstructionRegion& r) {
    auto f = [](float v) { return py_round(double(v), 4); };
    return {{"band", r.band},
            {"highlight_from", f(r.highlight_from)}, {"highlight_softness", f(r.highlight_softness)},
            {"highlight_strength", f(r.highlight_strength)},
            {"shadow_below", f(r.shadow_below)}, {"shadow_softness", f(r.shadow_softness)},
            {"shadow_strength", f(r.shadow_strength)},
            {"band_low", f(r.band_low)}, {"band_high", f(r.band_high)}, {"band_softness", f(r.band_softness)}};
}

ReconstructionRegion region_from_json(const nlohmann::json& j) {
    ReconstructionRegion r;
    r.enabled = true;
    auto g = [&](const char* k, float d) { return static_cast<float>(j.value(k, double(d))); };
    r.band = j.value("band", false);
    r.highlight_from = g("highlight_from", r.highlight_from);
    r.highlight_softness = g("highlight_softness", r.highlight_softness);
    r.highlight_strength = g("highlight_strength", r.highlight_strength);
    r.shadow_below = g("shadow_below", r.shadow_below);
    r.shadow_softness = g("shadow_softness", r.shadow_softness);
    r.shadow_strength = g("shadow_strength", r.shadow_strength);
    r.band_low = g("band_low", r.band_low);
    r.band_high = g("band_high", r.band_high);
    r.band_softness = g("band_softness", r.band_softness);
    return r;
}

// How the analytic master filled where the SDR clipped, as the EXR and the
// sidecar record it.
std::string clip_fill_text(const MasterRequest& q) {
    if (!q.clip_fill) return "off (clipped values left at the inverse's ceiling)";
    std::string t = "on (core/clip_fill: partial channels, smooth fill, dome)";
    for (const auto& c : q.clip_peaks) {
        char b[96];
        std::snprintf(b, sizeof b, "; peak %.0f nits at (%.3f, %.3f)", c.nits, c.x, c.y);
        t += b;
    }
    if (q.clip_fill_large_max_ev != ClipFillOptions{}.large_max_ev) {
        char b[64];
        std::snprintf(b, sizeof b, "; large dome limit %.6g EV", q.clip_fill_large_max_ev);
        t += b;
    }
    if (q.highlight_detail != 1.0) {
        char b[64];
        std::snprintf(b, sizeof b, "; near-clip detail x%.2f", q.highlight_detail);
        t += b;
    }
    if (q.lossy_source) t += "; lossy source (compression noise smoothed near white, hue kept)";
    return t;
}

pyjson::Value band_json(const MasterBand& b) {
    return pyjson::Dict{{"label", b.label}, {"low_nits", b.low_nits}, {"high_nits", b.high_nits}, {"ev", b.ev}};
}

}  // namespace

Result<MasterRequest> master_request_from_json(const std::string& text) {
    MasterRequest r;
    try {
        const auto j = nlohmann::json::parse(text);
        // A project is not a master-params file. Neither this reader nor its
        // legacy consumers may silently drop an unsupported input policy.
        if (j.contains("rudra_project"))
            return make_error(ErrorCode::Unsupported, "A RUDRA project cannot be read as legacy master parameters");
        if (j.contains("decode") && !j.at("decode").is_object())
            return make_error(ErrorCode::ParseError, "Invalid decode settings in master parameters");
        for (const auto* where : {&j, j.contains("decode") ? &j.at("decode") : &j}) {
            if (where->contains("headroom_policy") && where->at("headroom_policy") != "disabled")
                return make_error(ErrorCode::Unsupported, "This master-parameters path does not yet support headroom_policy");
        }
        r.checkpoint = j.value("checkpoint", std::string());
        r.analytic = j.value("analytic", false);
        r.preserve_outside = j.value("preserve_outside", true);
        r.recovery_mode = j.value("recovery_mode", std::string("all"));
        r.strength = j.value("strength", 1.0);
        r.region_softness_stops = j.value("region_softness_stops", 1.0);
        r.anchor = j.value("anchor", true);
        r.anchor_knee = j.value("anchor_knee", 0.9);
        r.carry_chroma = j.value("carry_chroma", true);
        r.shoulder_sdr_chroma = j.value("shoulder_sdr_chroma", false);
        r.chroma_knee = j.value("chroma_knee", 0.99);
        r.settle_grain = j.value("settle_grain", true);
        r.source_space = j.value("source_space", std::string("rec709"));
        r.container = j.value("container", std::string("aces"));
        r.exr_half = j.value("exr_half", true);
        r.exr_zip = j.value("exr_zip", false);
        r.exr_zip_lines = j.value("exr_zip_lines", 16) == 1 ? 1 : 16;   // 1.3: ZIPS
        // 1.3.2: every other compression; an unknown name is refused, not written uncompressed without a word.
        if (j.contains("exr_compression")) {
            r.exr_compression = j.value("exr_compression", std::string());
            if (!r.exr_compression.empty() && !parse_exr_compression(r.exr_compression))
                return make_error(ErrorCode::InvalidArgument, "Unknown EXR compression", r.exr_compression);
        }
        r.source_curve = j.value("source_curve", std::string("unknown"));
        r.own_codes = j.value("own_codes", false);   // 24 Nov 2026
        r.shoulder_hue_keep = j.value("shoulder_hue_keep", true);   // 7 Dec 2026: row 21b, on
        if (j.contains("calibration"))
            for (const auto& c : j.at("calibration"))
                r.calibration.push_back({c.at("code").get<int>(), c.at("nits").get<double>()});
        if (j.contains("reference")) {
            auto ref = reference_fit_from_json(j.at("reference").dump());
            if (!ref) return make_error(ErrorCode::ParseError, "The master parameters' reference is not a fit.", ref.error().message);
            r.reference = std::move(*ref);
        }
        if (j.contains("masks_file")) {
            r.masks_file = j.at("masks_file").get<std::string>();
            auto m = read_mask_set(r.masks_file);
            if (!m) return make_error(ErrorCode::ParseError, "The master parameters' masks could not be read.", m.error().message + ": " + m.error().detail);
            if (!m->empty()) r.masks = std::make_shared<const MaskSet>(std::move(*m));
        }
        if (j.contains("regions"))
            for (const auto& b : j.at("regions"))
                r.regions.push_back({b.value("label", std::string()), b.at("low_nits").get<double>(),
                                     b.at("high_nits").get<double>(), b.value("ev", 0.0)});
        if (j.contains("reconstruction_region") && !j.at("reconstruction_region").is_null()) {
            r.region = region_from_json(j.at("reconstruction_region"));
            if (const std::string why = reconstruction_region_error(r.region); !why.empty())
                return make_error(ErrorCode::InvalidArgument, why);
        }
        r.mattes = j.value("mattes", false);
        r.brackets = j.value("brackets", false);
        r.output_size = j.value("output_size", std::string("source"));
        if (!valid_output_size(r.output_size))
            return make_error(ErrorCode::InvalidArgument, "output_size is source, 2x, uhd or hd", r.output_size);
        r.clip_fill = j.value("clip_fill", true);
        r.clip_fill_large_max_ev = j.value("clip_fill_large_max_ev", r.clip_fill_large_max_ev);
        if (!std::isfinite(r.clip_fill_large_max_ev) || r.clip_fill_large_max_ev < 0.0 ||
            r.clip_fill_large_max_ev > ClipFillOptions{}.large_max_ev)
            return make_error(ErrorCode::InvalidArgument, "clip_fill_large_max_ev must be between 0 and 1.5 stops",
                              std::to_string(r.clip_fill_large_max_ev));
        r.highlight_detail = j.value("highlight_detail", 1.0);
        r.lossy_source = j.value("lossy_source", false);
        r.clip_fill_legacy_residual = j.value("clip_fill_legacy_residual", false);
        r.clip_fill_partial_lift_shared = j.value("clip_fill_partial_lift_shared", true);   // 7 Dec 2026: on (row 24b)
        r.clip_fill_partial_lift_soft_stops = j.value("clip_fill_partial_lift_soft_stops", 0.05);
        r.clean_skies = j.value("clean_skies", true);
        r.protect_black = j.value("protect_black", false);
        r.protect_texture = j.value("protect_texture", false);
        if (j.contains("reflection")) {   // 1.5 (5 Dec 2026)
            const auto& rj = j.at("reflection");
            ReflectionRequest& rf = r.reflection;
            rf.enabled = true;
            if (rj.contains("window")) {
                const auto& w = rj.at("window");
                rf.window.ellipse = w.value("shape", std::string("ellipse")) != "rectangle";
                rf.window.free = w.value("shape", std::string("ellipse")) == "free";   // 10 Dec 2026
                if (rf.window.free) {
                    rf.window.ellipse = false;
                    rf.window.smooth = w.value("smooth", true);
                    rf.window.points = reflection_points_from_json(w);
                }
                rf.window.cx = w.value("cx", 0.5f), rf.window.cy = w.value("cy", 0.5f);
                rf.window.w = w.value("w", 0.4f), rf.window.h = w.value("h", 0.4f);
                rf.window.angle_deg = w.value("angle", 0.0f), rf.window.feather = w.value("feather", 0.03f);
            }
            rf.amount = rj.value("amount", 1.0);
            rf.glass = rj.value("glass", false);
            rf.full_removal = rj.value("full_removal", false);
            rf.fill_mask = rj.value("fill_mask", false);
            rf.protect_shadows = rj.value("protect_shadows", false);
            rf.glass_falloff = rj.value("glass_falloff", 2.0);
            rf.view = rj.value("view", std::string("picture"));
            rf.source_bits = rj.value("source_bits", 8);
            if (const std::string why = reflection_window_error(rf.window); !why.empty())
                return make_error(ErrorCode::InvalidArgument, why);
            if (rj.contains("keys")) {   // 1.5 (10 Dec 2026)
                for (const auto& kj : rj.at("keys")) {
                    ReflectionKey k;
                    k.frame = kj.value("frame", 0);
                    k.window.ellipse = rf.window.ellipse;
                    k.window.free = rf.window.free, k.window.smooth = rf.window.smooth;   // 10 Dec 2026
                    if (k.window.free) k.window.points = kj.contains("points") ? reflection_points_from_json(kj) : rf.window.points;
                    k.window.cx = kj.value("cx", 0.5f), k.window.cy = kj.value("cy", 0.5f);
                    k.window.w = kj.value("w", 0.4f), k.window.h = kj.value("h", 0.4f);
                    k.window.angle_deg = kj.value("angle", 0.0f), k.window.feather = kj.value("feather", 0.03f);
                    k.amount = kj.value("amount", 1.0);
                    if (k.frame < 0) return make_error(ErrorCode::InvalidArgument, "reflection key frame must be 0 or more", std::to_string(k.frame));
                    if (const std::string why = reflection_window_error(k.window); !why.empty())
                        return make_error(ErrorCode::InvalidArgument, "reflection key at frame " + std::to_string(k.frame) + ": " + why);
                    if (!std::isfinite(k.amount) || k.amount < 0.0 || k.amount > 1.0)
                        return make_error(ErrorCode::InvalidArgument, "reflection key amount must be within 0 and 1", std::to_string(k.amount));
                    rf.keys.push_back(k);
                }
                sort_reflection_keys(rf.keys);
            }
            if (!std::isfinite(rf.amount) || rf.amount < 0.0 || rf.amount > 1.0)
                return make_error(ErrorCode::InvalidArgument, "reflection amount must be within 0 and 1", std::to_string(rf.amount));
            if (!std::isfinite(rf.glass_falloff) || rf.glass_falloff < 0.0 || rf.glass_falloff > 6.0)
                return make_error(ErrorCode::InvalidArgument, "reflection glass_falloff must be within 0 and 6", std::to_string(rf.glass_falloff));
            if (rf.view != "picture" && rf.view != "base" && rf.view != "specular")
                return make_error(ErrorCode::InvalidArgument, "reflection view must be picture, base or specular", rf.view);
            if (rf.source_bits < 8 || rf.source_bits > 16)
                return make_error(ErrorCode::InvalidArgument, "reflection source_bits must be within 8 and 16", std::to_string(rf.source_bits));
        }
        if (j.contains("dead_pixels")) {
            const auto& d = j.at("dead_pixels");
            r.dead_pixels = dead_pixels_from_json(d.value("spots", nlohmann::json::array()).dump());
            r.dead_pixels_width = d.value("width", 0);
            r.dead_pixels_height = d.value("height", 0);
        }
        if (!std::isfinite(r.highlight_detail) || r.highlight_detail < 0.0 || r.highlight_detail > 4.0)
            return make_error(ErrorCode::InvalidArgument, "highlight_detail must be within 0 and 4", std::to_string(r.highlight_detail));
        r.exposure_ev = j.value("exposure_ev", 0.0);
        if (!std::isfinite(r.exposure_ev) || std::fabs(r.exposure_ev) > 8.0)
            return make_error(ErrorCode::InvalidArgument, "exposure_ev must be within -8 and +8 stops", std::to_string(r.exposure_ev));
        if (j.contains("clip_peaks"))
            for (const auto& c : j.at("clip_peaks"))
                r.clip_peaks.push_back({c.at("x").get<double>(), c.at("y").get<double>(), c.at("nits").get<double>()});
    } catch (const std::exception& e) {
        return make_error(ErrorCode::ParseError, "The master parameters are not valid JSON.", e.what());
    }
    return r;
}

std::string reconstruction_region_json(const ReconstructionRegion& r) { return region_to_json(r).dump(); }

Result<ReconstructionRegion> reconstruction_region_from_json(const std::string& json_text) {
    ReconstructionRegion r;
    try {
        const auto j = nlohmann::json::parse(json_text);
        if (!j.is_object()) return make_error(ErrorCode::ParseError, "The reconstruction region is not an object.");
        r = region_from_json(j);
    } catch (const std::exception& e) {
        return make_error(ErrorCode::ParseError, "The reconstruction region is not valid JSON.", e.what());
    }
    if (const std::string why = reconstruction_region_error(r); !why.empty())
        return make_error(ErrorCode::InvalidArgument, why);
    return r;
}

std::string master_request_json(const MasterRequest& q) {
    nlohmann::json j{{"checkpoint", q.checkpoint},     {"preserve_outside", q.preserve_outside},
                     {"recovery_mode", q.recovery_mode}, {"strength", q.strength},
                     {"region_softness_stops", q.region_softness_stops}, {"anchor", q.anchor},
                     {"anchor_knee", q.anchor_knee},     {"carry_chroma", q.carry_chroma},
                     {"chroma_knee", q.chroma_knee},     {"settle_grain", q.settle_grain},
                     {"source_space", q.source_space},
                     {"container", q.container}};
    auto regions = nlohmann::json::array();
    for (const auto& b : q.regions)
        regions.push_back({{"label", b.label}, {"low_nits", b.low_nits}, {"high_nits", b.high_nits}, {"ev", b.ev}});
    j["regions"] = regions;
    if (q.source_curve != "unknown") j["source_curve"] = q.source_curve;
    if (q.own_codes) j["own_codes"] = true;   // 24 Nov 2026
    if (!q.shoulder_hue_keep) j["shoulder_hue_keep"] = false;   // row 21b: on unless asked off
    if (q.shoulder_sdr_chroma) j["shoulder_sdr_chroma"] = true;
    if (!q.exr_half) j["exr_half"] = false;
    if (q.exr_zip) j["exr_zip"] = true;
    if (q.exr_zip && q.exr_zip_lines == 1) j["exr_zip_lines"] = 1;   // 1.3: ZIPS
    if (!q.exr_compression.empty()) j["exr_compression"] = q.exr_compression;   // 1.3.2
    if (q.exposure_ev != 0.0) j["exposure_ev"] = q.exposure_ev;
    if (q.region.enabled) j["reconstruction_region"] = region_to_json(q.region);
    if (q.mattes) j["mattes"] = true;
    if (q.brackets) j["brackets"] = true;
    if (q.output_size != "source") j["output_size"] = q.output_size;
    if (q.analytic) j["analytic"] = true;
    if (!q.calibration.empty()) {
        auto cal = nlohmann::json::array();
        for (const auto& c : q.calibration) cal.push_back({{"code", c.code}, {"nits", c.nits}});
        j["calibration"] = cal;
    }
    if (!q.reference.empty())
        j["reference"] = nlohmann::json::parse(reference_fit_json(q.reference));
    if (!q.masks_file.empty()) j["masks_file"] = q.masks_file;
    if (!q.clip_fill) j["clip_fill"] = false;
    if (q.clip_fill_large_max_ev != ClipFillOptions{}.large_max_ev)
        j["clip_fill_large_max_ev"] = q.clip_fill_large_max_ev;
    if (q.highlight_detail != 1.0) j["highlight_detail"] = q.highlight_detail;
    if (q.lossy_source) j["lossy_source"] = true;
    if (q.clip_fill_legacy_residual) j["clip_fill_legacy_residual"] = true;
    if (!q.clip_fill_partial_lift_shared) j["clip_fill_partial_lift_shared"] = false;
    if (q.clip_fill_partial_lift_soft_stops != 0.05) j["clip_fill_partial_lift_soft_stops"] = q.clip_fill_partial_lift_soft_stops;
    if (!q.clean_skies) j["clean_skies"] = false;
    if (q.protect_black) j["protect_black"] = true;
    if (q.protect_texture) j["protect_texture"] = true;
    if (q.reflection.enabled) {   // 1.5 (5 Dec 2026)
        const ReflectionRequest& rf = q.reflection;
        j["reflection"] = {{"window", {{"shape", rf.window.free ? "free" : rf.window.ellipse ? "ellipse" : "rectangle"}, {"cx", rf.window.cx}, {"cy", rf.window.cy},
                                       {"w", rf.window.w}, {"h", rf.window.h}, {"angle", rf.window.angle_deg},
                                       {"feather", rf.window.feather}}},
                           {"amount", rf.amount}, {"glass", rf.glass}, {"glass_falloff", rf.glass_falloff}, {"view", rf.view},
                           {"source_bits", rf.source_bits}};
        if (rf.full_removal) j["reflection"]["full_removal"] = true;
        if (rf.full_removal && rf.fill_mask) j["reflection"]["fill_mask"] = true;
        if (rf.protect_shadows) j["reflection"]["protect_shadows"] = true;
        if (!rf.keys.empty()) {   // 1.5 (10 Dec 2026): only with keys, so a master without them reads as before
            auto keys = nlohmann::json::array();
            for (const auto& k : rf.keys) {
                nlohmann::json kj = {{"frame", k.frame}, {"cx", k.window.cx}, {"cy", k.window.cy}, {"w", k.window.w}, {"h", k.window.h},
                                     {"angle", k.window.angle_deg}, {"feather", k.window.feather}, {"amount", k.amount}};
                if (rf.window.free) kj["points"] = reflection_points_json(k.window.points);   // 10 Dec 2026
                keys.push_back(std::move(kj));
            }
            j["reflection"]["keys"] = std::move(keys);
        }
        if (rf.window.free) {   // 10 Dec 2026: a free shape (only then, so a master without one reads as before)
            j["reflection"]["window"]["smooth"] = rf.window.smooth;
            j["reflection"]["window"]["points"] = reflection_points_json(rf.window.points);
        }
    }
    if (!q.dead_pixels.empty())
        j["dead_pixels"] = {{"width", q.dead_pixels_width}, {"height", q.dead_pixels_height},
                            {"spots", nlohmann::json::parse(dead_pixels_json(q.dead_pixels))}};
    if (!q.clip_peaks.empty()) {
        auto peaks = nlohmann::json::array();
        for (const auto& c : q.clip_peaks) peaks.push_back({{"x", c.x}, {"y", c.y}, {"nits", c.nits}});
        j["clip_peaks"] = peaks;
    }
    return j.dump();
}

ClipFillOptions clip_fill_options(const MasterRequest& q) {
    ClipFillOptions o;
    o.enabled = q.clip_fill;
    o.large_max_ev = q.clip_fill_large_max_ev;
    o.overrides = q.clip_peaks;
    o.detail_gain = q.highlight_detail;
    o.legacy_residual = q.clip_fill_legacy_residual;
    o.partial_lift_shared = q.clip_fill_partial_lift_shared;
    o.partial_lift_soft_stops = q.clip_fill_partial_lift_soft_stops;
    return q.lossy_source ? lossy_source_clip_options(std::move(o)) : o;
}

Fields analytic_fields_for(const SdrImage& sdr, const MasterRequest& q, ClipFill* detail) {
    if (!q.clip_fill) return analytic_fields(sdr.height(), sdr.width());
    return clip_fill_fields(sdr, kAnalyticConstants, clip_fill_options(q), detail);
}

void apply_dead_pixel_fix(PlanarBuffer& rgb, const MasterRequest& q) {
    if (!q.dead_pixels.empty()) fix_dead_pixels(rgb, q.dead_pixels, q.dead_pixels_width, q.dead_pixels_height);
}

bool clean_skies_applies(const MasterRequest& q, int source_bits) { return q.analytic && q.clean_skies && source_bits == 8; }

SdrImage clean_skies_frame(const SdrImage& sdr, const MasterRequest& q, int source_bits, TemporalClean* temporal) {
    if (!clean_skies_applies(q, source_bits)) return sdr;
    PlanarBuffer x = sdr.buffer();
    clean_skies_sdr(x);
    if (q.protect_texture) restore_line_texture(x, sdr.buffer());
    if (temporal) temporal->apply(x);
    if (q.protect_black) {
        // Use one weight for RGB so a saturated channel does not shift hue.
        // Keep the denoiser history independent of the final blend.
        const auto& input = sdr.buffer();
        for (std::size_t i = 0; i < x.plane_size(); ++i) {
            const float top = std::max({input.plane(0)[i], input.plane(1)[i], input.plane(2)[i]});
            if (top >= 1.0f / 255.0f) continue;
            const float t = std::max(top, 0.0f) * 255.0f;
            const float weight = t * t * (3.0f - 2.0f * t);
            for (int c = 0; c < 3; ++c) {
                const float v = input.plane(c)[i];
                x.plane(c)[i] = v + weight * (x.plane(c)[i] - v);
            }
        }
    }
    return SdrImage(std::move(x));
}

namespace {
// The sidecar's and the EXR's words for it (analytic masters only).
std::string clean_skies_text(const MasterRequest& q, int source_bits) {
    if (!q.clean_skies) return "off";
    if (source_bits != 8) return "on: nothing to do on a deeper source";
    std::string text = q.protect_black ? "on: 8-bit source debanded with source black protected"
                                       : "on: 8-bit source debanded before the Source curve";
    if (q.protect_texture) text += "; fine lines protected";
    return text;
}
}  // namespace

bool reflection_acts(const ReflectionRequest& r, double exposure_ev) noexcept {
    const double amount = reflection_amount_at(r.keys, r.frame, r.amount);   // 1.5: at this frame's keys
    return r.enabled && (amount < 1.0 || (r.glass && exposure_ev < 0.0) || r.view != "picture");
}

ReflectionRequest reflection_at_frame(const ReflectionRequest& r) {
    if (r.keys.empty()) return r;
    ReflectionRequest out = r;
    out.window = reflection_window_at(r.keys, r.frame, r.window);
    out.amount = reflection_amount_at(r.keys, r.frame, r.amount);
    return out;
}

namespace {

// The master's nits (its own primaries; the split works per channel) through the Reflection controls, in place.
// Written back only inside the window (everywhere for the specular view), so every other pixel keeps its value.
void apply_reflection_request(NitsFrame& nits, const SdrImage& sdr, const ReflectionRequest& rf, SourceCurve curve, bool own_codes,
                              double exposure_ev, ReflectionHistory* history, std::vector<float>& holes) {
    const int w = nits.width(), h = nits.height();
    if (w <= 0 || h <= 0 || sdr.width() != w || sdr.height() != h) return;
    const std::size_t n = std::size_t(w) * std::size_t(h);
    constexpr double kWhite = 203.0;   // diffuse white, nits: the split works with white at 1.0
    SceneImage709 img(h, w);
    for (int c = 0; c < 3; ++c)
        for (std::size_t i = 0; i < n; ++i) img.buffer().plane(c)[i] = float(nits.plane(c)[i] / kWhite);
    std::vector<float> top(n);
    for (std::size_t i = 0; i < n; ++i)
        top[i] = std::max({sdr.buffer().plane(0)[i], sdr.buffer().plane(1)[i], sdr.buffer().plane(2)[i]});
    ReflectionSource src;
    src.top = top.data();
    src.bits = std::clamp(rf.source_bits, 8, 16);
    src.curve = curve;
    src.own_codes = own_codes;
    ReflectionSettings rs;
    rs.glass_falloff = float(std::clamp(rf.glass_falloff, 0.0, 6.0));
    rs.protect_shadows = rf.protect_shadows || rf.full_removal;
    rs.full_removal = rf.full_removal;
    rs.history = history;
    rs.frame = rf.frame;
    const std::vector<float> region = reflection_window_weights(rf.window, w, h);
    const ReflectionLayers L = separate_reflection(img, src, region, rs, rf.seed);
    if (L.empty()) return;
    const float k = float(std::clamp(rf.amount, 0.0, 1.0));
    if (rf.full_removal && rf.fill_mask && rf.view == "picture") {
        holes = L.generated;
        for (auto& a : holes) a *= 1.0f - k;
    }
    const bool specular = rf.view == "specular";
    double unexpose = 1.0;
    SceneImage709 out;
    if (rf.view == "base") {
        out = SceneImage709(L.base);
    } else if (specular) {
        out = img;
        for (int c = 0; c < 3; ++c)
            for (std::size_t i = 0; i < n; ++i) out.buffer().plane(c)[i] = std::max(img.buffer().plane(c)[i] - L.base.plane(c)[i], 0.0f);
    } else if (rf.glass && exposure_ev < 0.0) {
        out = apply_glass(img, L, float(exposure_ev), rs, k);
        unexpose = std::exp2(-exposure_ev);
    } else {
        out = apply_reflection(img, L, k);
    }
    for (int c = 0; c < 3; ++c)
        for (std::size_t i = 0; i < n; ++i)
            if (specular || L.region[i] > 0.0f) {
                const double v = double(out.buffer().plane(c)[i]) * unexpose * kWhite;
                if (std::isfinite(v)) nits.plane(c)[i] = v;   // 1.5 row 59: a value that is not finite keeps the master's
            }
}

}  // namespace

Result<GradedMaster> grade_master(const SdrImage& sdr, const Fields& fields, const FrameScalars& scalars,
                                  const ModelConstants& model, const MasterRequest& q, const HoldSettle& settle_hold) {
    auto mode = mode_of(q.recovery_mode);
    if (!mode) return mode.error();
    const auto source = parse_source_curve(q.source_curve);
    if (!source) return make_error(ErrorCode::InvalidArgument, "source_curve must be unknown, bt1886, bt1886_shadows, aces, hable, agx, camera_log, or clip", q.source_curve);
    if (q.region.enabled)
        if (const std::string why = reconstruction_region_error(q.region); !why.empty())
            return make_error(ErrorCode::InvalidArgument, why);
    CompositeParams cp;
    cp.mode = *mode;
    cp.strength = static_cast<float>(q.strength);
    cp.preserve_outside = q.preserve_outside;
    cp.region = q.region;
    cp.source = *source;
    cp.own_codes = q.own_codes;   // 24 Nov 2026: own codes as video codes under BT.1886
    cp.shoulder_hue_keep = q.shoulder_hue_keep;   // 7 Dec 2026: row 21b
    for (const auto& c : q.calibration)
        if (c.nits > 0.0 && c.code >= 0 && c.code <= 255) cp.calibration.push_back(c);
    if (!cp.calibration.empty() && !calibration_is_monotone(cp.calibration, cp.source, model.corpus_ev))
        return make_error(ErrorCode::InvalidArgument, "calibration anchors do not describe a monotone curve", q.source_curve);
    if (!q.reference.empty()) {
        if (int(q.reference.target_log2_nits.size()) != kSourceCurveKnots)
            return make_error(ErrorCode::InvalidArgument, "reference fit must carry 256 targets", q.reference.file);
        cp.reference = q.reference;
        cp.calibration.clear();   // a reference is an anchor at every code
    }
    if (q.masks && !q.masks->empty()) cp.masks = q.masks;   // painted masks (3.3), read by the chain
    GradedMaster g;
    g.network = composite(sdr, fields, scalars, model, cp);

    // The master chain, stage by stage (render_master_pixels without the
    // container step: write_aces_exr does that conversion itself).
    std::vector<RegionBand> bands;
    for (const auto& b : q.regions) bands.push_back({b.low_nits, b.high_nits, b.ev});
    if (bands.empty()) bands = default_region_bands();
    g.graded = any_graded(bands);
    g.nits = nits_from_network(g.network);
    // The grade goes LAST (core/master.cpp render_master_pixels, ui/server.py
    // since 9 Oct 2026): before the anchor, the anchor divided it back out.
    // The anchor follows the Source picker, its calibration and reference (13 Oct 2026).
    // The colour carry reads the SDR through the same curve (1.3.1, 25 Nov 2026).
    const std::vector<float> target_knots = anchor_target_knots(cp);
    const ShoulderHueKeep hue = shoulder_hue_keep_of(cp);   // 1.5.2: both read the SDR's colour as the baseline does
    if (q.anchor) anchor_to_sdr(g.nits, sdr, q.anchor_knee, kAnchorSoftness, settle_hold, target_knots, hue);
    if (q.shoulder_sdr_chroma && (!q.carry_chroma || cp.source != SourceCurve::Bt1886Shoulder ||
                                  !cp.calibration.empty() || !cp.reference.empty()))
        return make_error(ErrorCode::InvalidArgument,
                          "shoulder_sdr_chroma requires bt1886_shoulder and carry_chroma without a calibration or reference",
                          q.source_curve);
    // Keep the ordinary shoulder and grain pass as the luminance reference. Its
    // internal Rec.2020 weights differ from the physical Y of Rec.709 input.
    std::optional<NitsFrame> alternative;
    if (q.shoulder_sdr_chroma) {
        CompositeParams plain;
        plain.source = SourceCurve::Bt1886;
        plain.own_codes = cp.own_codes;
        alternative = g.nits;
        carry_source_chroma(*alternative, sdr, q.chroma_knee, kChromaSoftness, kChromaMaskSigma,
                            anchor_target_knots(plain));
    }
    if (q.carry_chroma) carry_source_chroma(g.nits, sdr, q.chroma_knee, kChromaSoftness, kChromaMaskSigma, target_knots, hue);
    if (q.settle_grain) settle_highlight_grain(g.nits, sdr, q.anchor_knee);
    if (alternative) {
        const auto space = primaries_of(q.source_space);
        if (!space) return space.error();
        const auto weights = normalized_primary_matrix(*space)[1];
        for (std::size_t i = 0; i < g.nits.plane_size(); ++i) {
            const auto luminance = [&](const NitsFrame& rgb) {
                return weights[0] * rgb.plane(0)[i] + weights[1] * rgb.plane(1)[i] + weights[2] * rgb.plane(2)[i];
            };
            const double from = luminance(*alternative), to = luminance(g.nits);
            if (from <= 1e-6 || to <= 1e-6) continue;
            for (int c = 0; c < 3; ++c) g.nits.plane(c)[i] = alternative->plane(c)[i] * (to / from);
        }
    }
    // 1.5 (5 Dec 2026): Reflection inside the drawn window, on the master at 0 EV, before the Region EV and Exposure (as
    // the plug-in does). Glass below 0 EV applies the exposure with the reflection's own fall, then takes it back out,
    // so apply_region_ev applies Exposure once for every pixel.
    if (reflection_acts(q.reflection, q.exposure_ev))
        apply_reflection_request(g.nits, sdr, reflection_at_frame(q.reflection), cp.source, q.own_codes, q.exposure_ev,
                                 q.reflection_history.get(), g.reflection_holes);
    apply_region_ev(g.nits, bands, q.region_softness_stops, double(model.max_hdr) * 10000.0, cp.masks.get(), q.exposure_ev);
    g.params = std::move(cp);
    return g;
}

Result<MasterResult> write_master(const SdrImage& sdr, int source_bits, const Fields& fields,
                                  const FrameScalars& scalars, const ModelConstants& model, const MasterRequest& q,
                                  const std::filesystem::path& out) {
    auto src = primaries_of(q.source_space);
    if (!src) return src.error();
    if (q.container != "aces" && q.container != "linear" && q.container != "acescg" && q.container != "rec709")
        return make_error(ErrorCode::InvalidArgument, "container must be aces, acescg, linear or rec709", q.container);
    auto g = grade_master(sdr, fields, scalars, model, q);
    if (!g) return g.error();
    const CompositeParams& cp = g->params;
    const NetworkLinearImage& network = g->network;
    const NitsFrame& nits = g->nits;
    const bool graded = g->graded;
    const auto source = parse_source_curve(q.source_curve);
    // The painted masks (3.3): written beside the master.
    std::filesystem::path masks_path;
    if (cp.masks) {
        masks_path = out;
        masks_path.replace_extension(".masks.png");
        if (auto w = write_mask_set(masks_path, *cp.masks); !w) return w.error();
    }
    // 1.3 (23 Nov 2026), Deliver's Output size: the master, its alpha, mattes and brackets are
    // written at the size asked for (core/resample.hpp, no ringing, nothing invented); the
    // reconstruction above ran at the source's, and its measurements stay on it.
    const OutputSize to = output_size(q.output_size, nits.width(), nits.height());
    const bool resized = to.width != nits.width() || to.height != nits.height();
    const NitsFrame sized = resized ? resample_hdr(nits, to.height, to.width) : NitsFrame{};
    const NitsFrame& out_nits = resized ? sized : nits;
    const PlanarBuffer linear = scene_linear(out_nits);

    const FrameStats stats = analyze_frame(out_nits, 0);
    const StaticMetadata md = maxcll_maxfall(std::span(&stats, 1));
    double peak = -INFINITY;
    for (double v : out_nits.span()) peak = std::max(peak, v);

    std::string region_text = "neutral";
    if (graded) {
        pyjson::List l;
        for (const auto& b : q.regions) l.push_back(band_json(b));
        region_text = pyjson::dumps(l);
    }
    ExrAttributes provenance{
        {"rudra:checkpoint", q.checkpoint},
        {"rudra:maxCLL", std::to_string(md.maxcll)},
        {"rudra:maxFALL", std::to_string(md.maxfall)},
        {"rudra:recoveryMode", q.recovery_mode},
        {"rudra:preserveOutside", q.preserve_outside ? "True" : "False"},
        {"rudra:regionEV", region_text},
        {"rudra:tiled", q.tiled ? "True" : "False"},
        {"rudra:anchored", q.anchor ? "True" : "False"},
        {"rudra:chromaCarried", q.carry_chroma ? "True" : "False"},
        {"rudra:grainSettled", q.settle_grain ? "True" : "False"},
        {"rudra:sourceSpace", q.source_space},
        {"rudra:appVersion", RUDRA_VERSION_LABEL},
        {"rudra:buildCommit", RUDRA_BUILD_COMMIT},
    };
    if (!q.checkpoint_sha256.empty()) provenance.emplace_back("rudra:checkpointSha256", q.checkpoint_sha256);
    std::string source_sha;
    if (!q.source_file.empty()) {
        auto h = sha256_file(q.source_file);
        if (!h) return h.error();
        source_sha = *h;
        provenance.emplace_back("rudra:sourceSha256", source_sha);
    }
    if (*source != SourceCurve::Unknown) provenance.emplace_back("rudra:sourceCurve", q.source_curve);
    if (q.own_codes && reads_video_codes(*source))   // 24 Nov 2026: how this curve read the codes
        provenance.emplace_back("rudra:sourceCodes", "own codes read as BT.709 video codes");
    if (q.exposure_ev != 0.0) {
        char b[32];
        std::snprintf(b, sizeof b, "%+.2f", q.exposure_ev);
        provenance.emplace_back("rudra:exposureEV", b);
    }
    if (q.analytic) provenance.emplace_back("rudra:reconstruction", "analytic (no model)");
    if (resized) provenance.emplace_back("rudra:outputSize", output_size_note(q.output_size, nits.width(), nits.height()));
    if (q.region.enabled) provenance.emplace_back("rudra:reconstructionRegion", region_to_json(q.region).dump());
    if (q.shoulder_sdr_chroma) provenance.emplace_back("rudra:chromaSource", "bt1886");
    if (!q.exr_half) provenance.emplace_back("rudra:sampleType", "float32");
    if (q.analytic) provenance.emplace_back("rudra:clipFill", clip_fill_text(q));
    if (q.analytic) provenance.emplace_back("rudra:cleanSkies", clean_skies_text(q, source_bits));
    if (!cp.reference.empty()) provenance.emplace_back("rudra:reference", cp.reference.file);
    if (cp.masks) provenance.emplace_back("rudra:masks", masks_path.filename().string());
    std::filesystem::path mattes_path, regions_path;
    std::array<double, kPixelClasses> class_share{};
    auto bracket_path = [&](double ev) {
        char b[32];
        std::snprintf(b, sizeof b, ".ev%+.0f.png", ev);
        std::filesystem::path p = out;
        return p.replace_extension(b);
    };
    if (q.brackets) {
        std::string names;
        for (double ev : kBracketStops) names += (names.empty() ? "" : ", ") + bracket_path(ev).filename().string();
        provenance.emplace_back("rudra:brackets", names);
    }
    if (q.mattes) {
        regions_path = out;
        regions_path.replace_extension(".regions.png");
        mattes_path = out;
        mattes_path.replace_extension(".mattes.exr");
        if (!q.mattes_dir.empty()) {   // a movie's frames: the mattes in their own folder
            std::error_code mec;
            std::filesystem::create_directories(q.mattes_dir, mec);
            if (mec) return make_error(ErrorCode::IoError, "Cannot create the mattes folder.", q.mattes_dir.string());
            mattes_path = q.mattes_dir / mattes_path.filename();
            regions_path = q.mattes_dir / regions_path.filename();
        }
        provenance.emplace_back("rudra:mattes", mattes_path.filename().string());
    }
    const bool aces = q.container == "aces";
    // RUDRA 1.1: ACEScg (AP1) and linear Rec.709 beside ACES 2065-1 and linear Rec.2020.
    const bool acescg = q.container == "acescg", rec709 = q.container == "rec709";
    const Primaries container_primaries = aces ? Primaries::Ap0 : acescg ? Primaries::Ap1 : rec709 ? Primaries::Rec709
                                                                                                  : Primaries::Rec2020;
    // The linear container is scene-linear Rec.2020, converted from the
    // plate's primaries and stamped so (it carried the plate's primaries
    // untagged until 9 Oct 2026, as the Studio did).
    const std::optional<PlanarBuffer> sized_alpha =
        resized && q.alpha && q.alpha->height() == nits.height() && q.alpha->width() == nits.width()
            ? std::optional<PlanarBuffer>(resample_hdr(*q.alpha, to.height, to.width)) : std::nullopt;
    const std::optional<PlanarBuffer>& alpha_in = resized ? sized_alpha : q.alpha;
    const PlanarBuffer* alpha = alpha_in && alpha_in->height() == linear.height() && alpha_in->width() == linear.width()
                                    ? &*alpha_in : nullptr;
    if (q.alpha && !alpha) return make_error(ErrorCode::InvalidArgument, "The alpha is not the size of the picture.");
    if (alpha && !aces && !acescg) provenance.emplace_back("rudra:alpha", "the source's straight alpha as A; RGB premultiplied by it (OpenEXR associated alpha)");
    auto rec2020_rgba = [&] {   // the linear container with A: RGB premultiplied, as the ACES writers do
        PlanarBuffer rgb = convert_primaries(linear, *src, rec709 ? Primaries::Rec709 : Primaries::Rec2020);
        if (!alpha) return rgb;
        PlanarBuffer rgba(4, rgb.height(), rgb.width());
        for (std::size_t i = 0; i < rgb.plane_size(); ++i) {
            const float a = std::clamp(alpha->plane(0)[i], 0.0f, 1.0f);
            for (int c = 0; c < 3; ++c) rgba.plane(c)[i] = rgb.plane(c)[i] * a;
            rgba.plane(3)[i] = a;
        }
        return rgba;
    };
    // Deliver's EXR compression (1.3; 1.3.2: every OpenEXR one, for ACES 2065-1 too, which is then no longer the
    // ST 2065-4 container and says so: deliver/exr.hpp).
    const bool reflection_fill = q.reflection.enabled && q.reflection.full_removal &&
                                 q.reflection.fill_mask;
    if (reflection_fill) provenance.emplace_back("rudra:reflectionFill", "unresolved-v1");
    const ExrCompression zip = exr_compression_from(q.exr_compression, q.exr_zip, q.exr_zip_lines);
    auto w = aces     ? write_aces_exr(out, linear, *src, 1.0, provenance, q.exr_half, nullptr, {}, alpha, zip)
             : acescg ? write_acescg_exr(out, linear, *src, 1.0, provenance, q.exr_half, nullptr, {}, alpha, zip)
                      : write_exr(out, rec2020_rgba(), q.exr_half, rec709 ? kRec709Chromaticities : kRec2020Chromaticities,
                                  provenance, nullptr, {}, zip);
    if (!w) return w.error();
    // A separate mask keeps the AP0 master RGB-only. Include an empty
    // mask at zero strength so AI Fill never defaults to the entire shot.
    std::filesystem::path reflection_mask;
    if (reflection_fill) {
        reflection_mask = out;
        reflection_mask.replace_extension(".reflection.png");
        Png8 mask{to.width, to.height, 1, {}};
        mask.data.resize(std::size_t(to.width) * to.height);
        if (!g->reflection_holes.empty()) {
            for (int y = 0; y < to.height; ++y) for (int x = 0; x < to.width; ++x) {
                const int sy = int((y + 0.5) * nits.height() / to.height);
                const int sx = int((x + 0.5) * nits.width() / to.width);
                const float a = g->reflection_holes[std::size_t(sy) * nits.width() + sx];
                mask.data[std::size_t(y) * to.width + x] = std::uint8_t(std::lround(255 * std::clamp(a, 0.0f, 1.0f)));
            }
        }
        if (auto written = write_png8(reflection_mask, mask); !written) return written.error();
    }

    // RUDRA 1.1 priority 4: the brackets from the EXR as written, and the preview-to-export check.
    std::vector<std::filesystem::path> bracket_files;
    CodeDelta bracket_delta;
    if (q.brackets) {
        auto back = read_exr(out);
        if (!back) return back.error();
        const int bh = back->pixels.height(), bw = back->pixels.width();
        PlanarBuffer rgb(3, bh, bw);
        for (int c = 0; c < 3; ++c) std::copy_n(back->pixels.plane(c), rgb.plane_size(), rgb.plane(c));
        rgb = convert_primaries(rgb, container_primaries, *src);
        const float to_net = float(kDiffuseWhite.v) / 10000.0f;   // scene linear (203 nits = 1.0) -> network units
        PlanarBuffer exported(3, bh, bw), shown(3, bh, bw);
        for (std::size_t i = 0; i < rgb.plane_size(); ++i) {
            const float a = back->pixels.channels() == 4 ? back->pixels.plane(3)[i] : 1.0f;
            for (int c = 0; c < 3; ++c) {
                shown.plane(c)[i] = linear.plane(c)[i] * to_net;
                // premultiplied A: unpremultiply; where A is 0 there is no colour to compare
                exported.plane(c)[i] = a > 0.0f ? rgb.plane(c)[i] / a * to_net : shown.plane(c)[i];
            }
        }
        const NetworkLinearImage exp_img(std::move(exported)), shown_img(std::move(shown));
        for (double ev : kBracketStops) {
            const Rgb8Image from_file = exposure_bracket(exp_img, ev, *src);
            const CodeDelta d = code_delta(from_file, exposure_bracket(shown_img, ev, *src));
            bracket_delta.max_code_delta = std::max(bracket_delta.max_code_delta, d.max_code_delta);
            bracket_delta.pixels_differing = std::max(bracket_delta.pixels_differing, d.pixels_differing);
            const auto path = bracket_path(ev);
            if (auto wp = write_png8(path, Png8{from_file.width, from_file.height, 3, from_file.rgb}); !wp) return wp.error();
            bracket_files.push_back(path);
        }
    }

    pyjson::List regions_json;
    for (const auto& b : q.regions) regions_json.push_back(band_json(b));
    // Roadmap 3.5: where this reconstruction departs from what the SDR
    // supports, measured on the composite against its corrected baseline
    // (before the grade, which is the artist's, not the network's).
    // 7 Dec 2026: the composite's own baseline, the shoulder's hue kept (row 21b). Built without it, a bright saturated
    // colour read as changed (rudra.changed, the classes, reinterpreted %) where nothing had been reconstructed.
    const NetworkLinearImage baseline = corrected_baseline(sdr, model.corpus_ev, baseline_curve_params(scalars, cp, model.corpus_ev),
                                                           shoulder_hue_keep_of(cp));
    const SupportStats support = support_stats(network, baseline, sdr);
    pyjson::List matte_names;
    if (q.mattes) {   // RUDRA 1.1 priority 3: the reconstruction's mattes, before the grade
        const CompositeParams plain = ungraded(cp);
        const bool graded_any = any_graded(cp.regions) || cp.exposure_ev != 0.0;
        const NetworkLinearImage recon = graded_any ? composite(sdr, fields, scalars, model, plain) : network;
        ReconstructionMattes m = reconstruction_mattes(sdr, fields, scalars, plain, recon, baseline);
        // RUDRA 1.1 priority 5: what each pixel is, how tightly the SDR pins it, and a picture of both.
        PixelClassMap classes = classify_pixels(sdr, recon, baseline);
        class_share = classes.share;
        {
            const Rgb8Image grey = exposure_bracket(recon, 0.0, *src);
            const int W = sdr.width(), H = sdr.height();
            Png8 pic{W, H, 3, std::vector<std::uint8_t>(std::size_t(W) * std::size_t(H) * 3)};
            auto edge = [&](int x, int y) {   // the region's boundary: weight 0 beside weight > 0
                if (!m.region) return false;
                const float* rw = m.region->plane(0);
                const bool in = rw[std::size_t(y) * std::size_t(W) + std::size_t(x)] > 0.0f;
                for (auto [dx, dy] : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
                    const int u = x + dx, v = y + dy;
                    if (u < 0 || v < 0 || u >= W || v >= H) continue;
                    if ((rw[std::size_t(v) * std::size_t(W) + std::size_t(u)] > 0.0f) != in) return true;
                }
                return false;
            };
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const std::size_t i = std::size_t(y) * std::size_t(W) + std::size_t(x);
                    const float l = (0.2126f * grey.rgb[i * 3] + 0.7152f * grey.rgb[i * 3 + 1] + 0.0722f * grey.rgb[i * 3 + 2]) / 255.0f;
                    const int k = classes.cls[i];
                    const float mix = k >= 2 ? kMapMix : 0.0f;
                    const bool on_edge = edge(x, y);
                    for (int c = 0; c < 3; ++c) {
                        float v = (1.0f - mix) * l * kMapGrey + mix * kPixelClassColour[std::size_t(k)][std::size_t(c)];
                        if (on_edge) v = 1.0f;
                        pic.data[i * 3 + std::size_t(c)] = std::uint8_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
                    }
                }
            if (auto wp = write_png8(regions_path, pic); !wp) return wp.error();
        }
        PlanarBuffer class_plane(1, sdr.height(), sdr.width());
        for (std::size_t i = 0; i < classes.cls.size(); ++i)
            class_plane.plane(0)[i] = float(classes.cls[i]) / float(kPixelClasses - 1);
        NamedPlanes planes;
        planes.emplace_back("rudra.class", std::move(class_plane));
        planes.emplace_back("rudra.confidence", std::move(classes.confidence));
        planes.emplace_back("rudra.highlight", std::move(m.highlight));
        planes.emplace_back("rudra.shadow", std::move(m.shadow));
        planes.emplace_back("rudra.changed", std::move(m.changed));
        if (m.region) planes.emplace_back("rudra.region", std::move(*m.region));
        if (cp.masks)
            for (int band : cp.masks->bands()) {
                PlanarBuffer p(1, sdr.height(), sdr.width());
                for (int y = 0; y < sdr.height(); ++y)
                    for (int x = 0; x < sdr.width(); ++x)
                        p.at(0, y, x) = cp.masks->weight(band, x, y, sdr.width(), sdr.height());
                planes.emplace_back("rudra.paint." + std::to_string(band), std::move(p));
            }
        for (const auto& pl : planes) matte_names.push_back(pl.first);
        if (resized)   // 1.3: the mattes line up with the master they belong to
            for (auto& pl : planes) pl.second = resample_hdr(pl.second, to.height, to.width);
        ExrAttributes ma{{"rudra:mattesOf", out.filename().string()},
                         {"rudra:mattes", "highlight / shadow: the gate's priors as applied (mode, region, strength, "
                                          "recovery mask); changed: 1 where the reconstruction differs from the baseline; "
                                          "region: the luminance region; paint.N: painted mask N; class: 0 preserved, "
                                          "0.25 follows, 0.5 reconstructed, 0.75 estimated, 1 generated; confidence: "
                                          "how tightly the SDR pins the value (not a probability). Before the grade."},
                         {"rudra:appVersion", RUDRA_VERSION_LABEL}};
        // 1.3.2: the master's EXR compression when it is lossless; a matte is kept exact (ZIP) under a lossy one.
        const ExrCompression matte_zip = !exr_compression_lossy(zip) ? zip : exr_zip_available() ? ExrCompression::Zip : ExrCompression::None;
        if (auto wm = write_mattes_exr(mattes_path, planes, ma, matte_zip); !wm) return wm.error();
    }
    auto pct3 = [](double v) {
        char b[64];
        std::snprintf(b, sizeof b, "%.3f", v);
        return std::strtod(b, nullptr);
    };
    pyjson::Dict sidecar_dict{
        {"maxcll_nits", md.maxcll},
        {"maxfall_nits", md.maxfall},
        {"peak_nits", py_round1(peak)},
        {"resolution", pyjson::List{linear.width(), linear.height()}},
        {"source_bits", source_bits},
        {"container", aces ? "ACES 2065-1 (AP0)" : acescg ? "ACEScg (AP1)" : rec709 ? "scene-linear Rec.709"
                                                                                 : "scene-linear Rec.2020"},
        {"transfer", "linear"},
        {"diffuse_white_nits", 203.0},
        {"checkpoint", q.checkpoint},
        {"recovery_mode", q.recovery_mode},
        {"residual_strength", q.strength},
        {"preserve_outside", q.preserve_outside},
        {"region_ev", graded ? pyjson::Value(regions_json) : pyjson::Value(nullptr)},
        {"region_softness_stops", graded ? pyjson::Value(q.region_softness_stops) : pyjson::Value(nullptr)},
        {"tiled", q.tiled},
        {"app_version", RUDRA_VERSION_LABEL},
        {"build_commit", RUDRA_BUILD_COMMIT},
        {"invented_pixels", pyjson::Dict{
             {"invented_pct", pct3(support.invented_pct)},
             {"reinterpreted_pct", pct3(support.reinterpreted_pct)},
             {"sdr_without_detail_pct", pct3(support.sdr_without_detail_pct)},
             {"threshold_stops", kChangeStops},
             {"basis", "composite vs corrected baseline, max(R,G,B); invented where the SDR's max code is >= 254 or <= 1"},
         }},
    };
    if (!q.checkpoint_sha256.empty()) sidecar_dict.emplace_back("checkpoint_sha256", q.checkpoint_sha256);
    if (!source_sha.empty()) sidecar_dict.emplace_back("source_sha256", source_sha);
    if (q.shoulder_sdr_chroma) sidecar_dict.emplace_back("shoulder_sdr_chroma", true);
    if (*source != SourceCurve::Unknown) sidecar_dict.emplace_back("source_curve", q.source_curve);
    if (q.exposure_ev != 0.0) sidecar_dict.emplace_back("exposure_ev", q.exposure_ev);
    if (resized)
        sidecar_dict.emplace_back("output_size", pyjson::Dict{{"choice", q.output_size},
                                                              {"source_resolution", pyjson::List{nits.width(), nits.height()}},
                                                              {"note", output_size_note(q.output_size, nits.width(), nits.height())}});
    if (q.brackets) {
        pyjson::List files, evs;
        for (const auto& f : bracket_files) files.push_back(f.filename().string());
        for (double ev : kBracketStops) evs.push_back(ev);
        sidecar_dict.emplace_back("brackets", pyjson::Dict{
            {"files", files}, {"ev", evs},
            {"view", "SDR, sRGB, Rec.709; diffuse white (203 nits) at code 255 at 0 EV; from the EXR as written"},
            {"preview_vs_export", pyjson::Dict{
                 {"max_code_delta", std::int64_t(bracket_delta.max_code_delta)},
                 {"pixels_differing_pct", py_round(100.0 * bracket_delta.pixels_differing, 3)},
                 {"basis", "the same brackets from the picture in memory (what the viewer shows) against the EXR read back; "
                           "a half master differs by its half-float rounding"}}}});
    }
    if (q.mattes) {
        sidecar_dict.emplace_back("mattes", pyjson::Dict{{"file", mattes_path.filename().string()},
                                                         {"channels", matte_names},
                                                         {"basis", "before the grade (no Region EV, no exposure)"}});
        sidecar_dict.emplace_back("pixel_classes", pyjson::Dict{
            {"picture", regions_path.filename().string()},
            {"preserved_pct", pct3(100.0 * class_share[0])},
            {"follows_pct", pct3(100.0 * class_share[1])},
            {"reconstructed_pct", pct3(100.0 * class_share[2])},
            {"estimated_pct", pct3(100.0 * class_share[3])},
            {"generated_pct", pct3(100.0 * class_share[4])},
            {"confidence", "a constraint score: 1 preserved / follows, 1/(1+|d|) reconstructed, "
                           "0.5/(1+|d|) estimated, 0 generated; d in stops. Not a probability"}});
    }
    if (q.region.enabled) {
        const auto rj = region_to_json(q.region);
        pyjson::Dict d;
        for (const auto& [k, v] : rj.items()) {
            if (v.is_boolean()) d.emplace_back(k, v.get<bool>());
            else d.emplace_back(k, v.get<double>());
        }
        d.emplace_back("outside", "the baseline, bit for bit (gate exactly 0)");
        sidecar_dict.emplace_back("reconstruction_region", pyjson::Value(d));
    }
    // 1.2.7 (multi-role review of 1.2.6): the light the frame's bright pixels reach without its last
    // 0.02 % (the HDR10+ analysis's top percentile), so a QC can tell a MaxCLL set by a few pixels.
    sidecar_dict.emplace_back("light_p99_98_nits", py_round1(stats.percentiles_nits.back()));
    if (q.analytic) sidecar_dict.emplace_back("reconstruction", "analytic (no model)");
    if (q.analytic) sidecar_dict.emplace_back("clip_fill", clip_fill_text(q));
    if (q.analytic) sidecar_dict.emplace_back("clean_skies", clean_skies_text(q, source_bits));
    if (!cp.calibration.empty()) {
        pyjson::List cal;
        for (const auto& c : cp.calibration)
            cal.push_back(pyjson::Dict{{"code", std::int64_t(c.code)}, {"nits", c.nits}});
        sidecar_dict.emplace_back("calibration", cal);
    }
    if (!cp.reference.empty()) {
        const auto& rf = cp.reference;
        pyjson::List target;
        for (float v : rf.target_log2_nits) target.push_back(py_round(double(v), 4));
        sidecar_dict.emplace_back("reference", pyjson::Dict{
            {"file", rf.file},
            {"samples", std::int64_t(rf.samples)},
            {"codes_seen", std::int64_t(rf.codes_seen)},
            {"exposure_stops", py_round(reference_exposure(rf, cp.source, model.corpus_ev), 3)},
            {"residual_mean_stops", py_round(rf.residual_mean, 3)},
            {"residual_p95_stops", py_round(rf.residual_p95, 3)},
            {"target_log2_nits", target},
        });
    }
    if (cp.masks) {
        pyjson::List bands_json;
        pyjson::Dict coverage;
        for (int b : cp.masks->bands()) {
            bands_json.push_back(std::int64_t(b));
            coverage.emplace_back(std::to_string(b), py_round(cp.masks->coverage(b), 4));
        }
        sidecar_dict.emplace_back("masks", pyjson::Dict{
            {"file", masks_path.filename().string()},
            {"width", std::int64_t(cp.masks->width)},
            {"height", std::int64_t(cp.masks->height)},
            {"bands", bands_json},
            {"coverage", coverage},
        });
    }
    const pyjson::Value sidecar = std::move(sidecar_dict);
    std::filesystem::path side = out;
    side.replace_extension(".json");
    if (auto s = write_text_file(side, pyjson::dumps(sidecar, 2)); !s) return s.error();

    MasterResult r;
    r.maxcll = md.maxcll;
    r.maxfall = md.maxfall;
    r.peak_nits = py_round1(peak);
    r.width = linear.width();
    r.height = linear.height();
    r.source_bits = source_bits;
    r.exr = out;
    r.sidecar = side;
    if (cp.masks) r.masks = masks_path;
    if (q.mattes) r.mattes = mattes_path;
    if (q.mattes) r.regions = regions_path;
    r.reflection_mask = reflection_mask;
    r.brackets = bracket_files;
    if (q.brackets) r.bracket_max_code_delta = bracket_delta.max_code_delta;
    return r;
}

namespace {

std::string strip(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r\n\f\v");
    if (a == std::string::npos) return {};
    const auto b = s.find_last_not_of(" \t\r\n\f\v");
    return s.substr(a, b - a + 1);
}

// Path.expanduser(): a leading ~ is the home folder.
std::filesystem::path expand_user(const std::string& s) {
    if (s.empty() || s[0] != '~' || (s.size() > 1 && s[1] != '/' && s[1] != '\\')) return std::filesystem::path(s);
    const char* home = std::getenv("HOME");
#ifdef _WIN32
    if (!home) home = std::getenv("USERPROFILE");
#endif
    return home ? std::filesystem::path(home) / std::filesystem::path(s.size() > 2 ? s.substr(2) : std::string())
                : std::filesystem::path(s);
}

std::string six(int v) {
    char b[16];
    std::snprintf(b, sizeof b, "%06d", v);
    return b;
}

}  // namespace

Result<std::vector<std::filesystem::path>> master_targets(const RenderPlan& plan) {
    namespace fs = std::filesystem;
    fs::path folder = expand_user(strip(plan.render_dir));
    if (strip(plan.render_dir).empty() || !folder.is_absolute())
        return make_error(ErrorCode::InvalidArgument, "Choose an absolute render folder on the Studio computer");
    std::error_code ec;
    const fs::path resolved = fs::weakly_canonical(folder, ec);   // Path.resolve(): links followed, . and .. gone
    if (!ec) folder = resolved;
    const std::string name = strip(plan.render_name);
    static const std::regex bad("[^A-Za-z0-9_.-]");
    if (name.empty() || name == "." || name == ".." || std::regex_search(name, bad))
        return make_error(ErrorCode::InvalidArgument,
                          "Render name must contain only letters, numbers, dots, underscores or hyphens");
    const long long count = plan.render_count, start = plan.frame_start;
    if (count < 1 || count > 100000 || start < 0 || start + count > 100000000)
        return make_error(ErrorCode::InvalidArgument, "Invalid frame range");
    if (!plan.sequence && count != 1) return make_error(ErrorCode::InvalidArgument, "Image render requires one frame");
    std::vector<fs::path> targets;
    for (long long i = 0; i < count; ++i)
        targets.push_back(folder / (!plan.sequence ? name + ".exr"
                                    : plan.padding == 6 ? name + "." + six(int(start + i)) + ".exr"
                                                        : [&] {
                                                              char num[24];
                                                              std::snprintf(num, sizeof num, "%0*lld", std::clamp(plan.padding, 1, 10), start + i);
                                                              return name + "." + num + ".exr";
                                                          }()));
    for (const auto& out : targets) {
        fs::path side = out;
        side.replace_extension(".json");
        if (fs::exists(out) || fs::exists(side))
            return make_error(ErrorCode::InvalidArgument, "Refusing to overwrite existing render: " + out.string());
    }
    return targets;
}

Result<MasterResult> publish_master(const SdrImage& sdr, int source_bits, const Fields& fields,
                                    const FrameScalars& scalars, const ModelConstants& model,
                                    const MasterRequest& request, const std::filesystem::path& out) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    if (ec) return make_error(ErrorCode::IoError, "Cannot create the render folder.", ec.message());
    // Stage both files, then publish without replacing any existing file.
    std::random_device rd;
    fs::path staging;
    for (int attempt = 0; attempt < 16; ++attempt) {
        char tag[16];
        std::snprintf(tag, sizeof tag, "%08x", unsigned(rd()));
        staging = out.parent_path() / (std::string(".rudra-render-") + tag);
        if (fs::create_directory(staging, ec) && !ec) break;
        staging.clear();
    }
    if (staging.empty()) return make_error(ErrorCode::IoError, "Cannot stage the render.", out.parent_path().string());
    struct Cleanup {
        fs::path dir;
        ~Cleanup() {
            std::error_code e;
            fs::remove_all(dir, e);
        }
    } cleanup{staging};
    const fs::path staged = staging / out.filename();
    auto r = write_master(sdr, source_bits, fields, scalars, model, request, staged);
    if (!r) return r.error();
    fs::path staged_side = staged, side = out;
    staged_side.replace_extension(".json");
    side.replace_extension(".json");
    // A hard link fails if the name exists: nothing is ever replaced. Where
    // the file system has no links, a copy that refuses to overwrite.
    auto place = [](const fs::path& from, const fs::path& to) -> std::error_code {
        std::error_code e;
        fs::create_hard_link(from, to, e);
        if (e && !fs::exists(to)) {
            e.clear();
            fs::copy_file(from, to, fs::copy_options::none, e);
        }
        return e;
    };
    if (auto e = place(staged, out))
        return make_error(ErrorCode::IoError, "Refusing to overwrite existing render: " + out.string(), e.message());
    if (auto e = place(staged_side, side)) {
        fs::remove(out, ec);
        return make_error(ErrorCode::IoError, "Refusing to overwrite existing render: " + side.string(), e.message());
    }
    // 5 Nov 2026: the files written beside the master go with it (the painted masks were
    // written into the staging folder and removed with it before this).
    std::vector<fs::path> placed;
    r->masks.clear();
    if (request.mattes_dir.empty()) {   // written in their own folder already when it is set
        r->mattes.clear();
        r->regions.clear();
    }
    r->reflection_mask.clear();
    r->brackets.clear();
    for (const char* ext : {".masks.png", ".mattes.exr", ".regions.png", ".reflection.png", ".ev-2.png", ".ev+0.png", ".ev+2.png"}) {
        fs::path from = staged, to = out;
        from.replace_extension(ext);
        to.replace_extension(ext);
        if (!fs::exists(from)) continue;
        if (auto e = place(from, to)) {
            for (const auto& p : placed) fs::remove(p, ec);
            fs::remove(side, ec);
            fs::remove(out, ec);
            return make_error(ErrorCode::IoError, "Refusing to overwrite existing render: " + to.string(), e.message());
        }
        placed.push_back(to);
        const std::string e(ext);
        if (e == ".masks.png") r->masks = to;
        else if (e == ".mattes.exr") r->mattes = to;
        else if (e == ".regions.png") r->regions = to;
        else if (e == ".reflection.png") r->reflection_mask = to;
        else r->brackets.push_back(to);
    }
    r->exr = out;
    r->sidecar = side;
    return r;
}

}  // namespace rudra
