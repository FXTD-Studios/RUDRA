#include "rudra/engine/project.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

#include "rudra/core/source_curve.hpp"
#include "rudra/media/exr_input.hpp"
#include "rudra/platform/io_error.hpp"
#include "rudra/video/headroom_render.hpp"

namespace rudra {

namespace fs = std::filesystem;
using json = nlohmann::json;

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

std::string utf8(const fs::path& p) {
    const std::u8string u = p.generic_u8string();
    return std::string(u.begin(), u.end());
}
fs::path from_utf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

// A path for the file: absolute as given, plus relative when it is under the project's folder.
json path_json(const fs::path& p, const fs::path& base) {
    json j = {{"path", utf8(p)}};
    std::error_code ec;
    const fs::path rel = fs::relative(p, base, ec);
    if (!ec && !rel.empty() && *rel.begin() != "..") j["relative"] = utf8(rel);
    return j;
}

fs::path path_from(const json& j, const fs::path& base) {
    if (j.is_string()) return from_utf8(j.get<std::string>());
    if (j.contains("relative")) {
        const fs::path rel = base / from_utf8(j["relative"].get<std::string>());
        std::error_code ec;
        if (fs::exists(rel, ec)) return rel.lexically_normal();
    }
    return from_utf8(j.value("path", std::string()));
}

json reference_json(const ReferenceFit& r) {
    return {{"file", r.file},
            {"target_log2_nits", r.target_log2_nits},
            {"samples_per_code", r.samples_per_code},
            {"residual_mean", r.residual_mean},
            {"residual_p95", r.residual_p95},
            {"samples", r.samples},
            {"codes_seen", r.codes_seen}};
}

ReferenceFit reference_from(const json& j) {
    ReferenceFit r;
    r.file = j.value("file", std::string());
    r.target_log2_nits = j.value("target_log2_nits", std::vector<float>{});
    r.samples_per_code = j.value("samples_per_code", std::vector<int>{});
    r.residual_mean = j.value("residual_mean", 0.0);
    r.residual_p95 = j.value("residual_p95", 0.0);
    r.samples = j.value("samples", 0LL);
    r.codes_seen = j.value("codes_seen", 0);
    return r;
}

Result<void> validate_headroom_project(const Project& p, bool require_loaded_masks = false) {
    if (p.grade.headroom_policy != HeadroomPolicy::Bt1886V1 || p.source_kind != "movie" ||
        p.sources.size() != 1 || p.sources.front().empty() || p.frame < 0)
        return make_error(ErrorCode::ContractMismatch, "Headroom projects require a single movie and a valid frame");
    if (p.use_model || !p.package.empty() || p.grade.source != "bt1886" || p.grade.clip_fill ||
        !p.grade.clip_peaks.empty() || !p.grade.calibration.empty() || !p.grade.reference.empty())
        return make_error(ErrorCode::ContractMismatch, "Headroom projects require analytic BT.1886 without clip fill, calibration or reference");
    if (require_loaded_masks && !p.masks_file.empty() && !p.grade.masks)
        return make_error(ErrorCode::InvalidArgument, "Load the headroom project's painted masks before saving or rendering it");
    // Unlike v1, do not pull unsupported saved settings into the UI's range.
    if (!std::isfinite(p.grade.exposure_ev) || p.grade.exposure_ev < kExposureMin || p.grade.exposure_ev > kExposureMax ||
        !std::isfinite(p.peak_ev) || p.peak_ev < -1 || p.peak_ev > 5 ||
        !std::isfinite(p.anchor_knee) || p.anchor_knee < .5 || p.anchor_knee > .99)
        return make_error(ErrorCode::InvalidArgument, "Headroom project settings exceed supported UI ranges");
    MasterRequest q;
    q.anchor = p.anchor; q.carry_chroma = p.carry_chroma; q.settle_grain = p.settle_grain;
    q.recovery_mode = p.grade.mode; q.strength = p.grade.strength; q.preserve_outside = p.grade.preserve;
    q.container = p.container; q.exposure_ev = p.grade.exposure_ev; q.masks = p.grade.masks;
    q.region = p.grade.region;
    for (const auto& r : p.grade.regions) {
        if (!std::isfinite(r.ev) || r.ev < -4 || r.ev > 4)
            return make_error(ErrorCode::InvalidArgument, "Headroom project region EV exceeds supported UI ranges");
        q.regions.push_back({r.label, r.low_nits, r.high_nits, r.ev});
    }
    return validate_headroom_grade(q);
}

}  // namespace

fs::path project_masks_path(const fs::path& project_file) {
    // <name>.rudra.masks.png: not <name>.masks.png, which a master <name>.exr
    // in the same folder writes for its own masks.
    fs::path p = project_file;
    p += ".masks.png";
    return p;
}

Project project_from_session(const Session& s) {
    Project p;
    p.grade = s.grade;
    p.peak_ev = s.peak_ev;
    p.anchor = s.anchor;
    p.carry_chroma = s.carry_chroma;
    p.anchor_knee = s.anchor_knee;
    p.container = s.container;
    return p;
}

std::string project_json(const Project& p, const fs::path& project_file) {
    const fs::path base = project_file.parent_path();
    json sources = json::array();
    for (const auto& s : p.sources) sources.push_back(path_json(s, base));
    json regions = json::array();
    for (const auto& r : p.grade.regions)
        regions.push_back({{"label", r.label}, {"low_nits", r.low_nits}, {"high_nits", r.high_nits}, {"ev", r.ev}});
    json calibration = json::array();
    for (const auto& c : p.grade.calibration) calibration.push_back({{"code", c.code}, {"nits", c.nits}});
    json clip_peaks = json::array();
    for (const auto& c : p.grade.clip_peaks) clip_peaks.push_back({{"x", c.x}, {"y", c.y}, {"nits", c.nits}});
    json j = {
        {"rudra_project", p.grade.headroom_policy == HeadroomPolicy::Disabled ? 1 : kProjectVersion},
        {"app_version", p.app_version},
        {"shot", {{"kind", p.source_kind}, {"sources", sources}, {"frame", p.frame}}},
        {"model",
         {{"package", p.package.empty() ? json() : path_json(p.package, base)},
          {"backend", p.backend},
          {"use", p.use_model}}},
        {"grade",
         {{"mode", p.grade.mode},
          {"strength", p.grade.strength},
          {"preserve", p.grade.preserve},
          {"regions", regions},
          {"source", p.grade.source},
          {"calibration", calibration},
          {"reference", p.grade.reference.empty() ? json() : reference_json(p.grade.reference)},
          {"masks", p.grade.masks && !p.grade.masks->empty()
                        ? json(utf8(project_masks_path(project_file).filename()))
                        : json()},
          {"clip_fill", p.grade.clip_fill},
          {"clip_peaks", clip_peaks},
          {"highlight_detail", p.grade.highlight_detail},
          {"exposure_ev", p.grade.exposure_ev}}},
        {"view", {{"peak_ev", p.peak_ev}}},
        {"deliver",
         {{"anchor", p.anchor}, {"anchor_knee", p.anchor_knee}, {"carry_chroma", p.carry_chroma}, {"container", p.container}}},
    };
    if (!p.timeline_json.empty()) {   // 1.5: the shot's in, out and markers
        json tl = json::parse(p.timeline_json, nullptr, false);
        if (tl.is_object()) j["timeline"] = tl;
    }
    if (!p.media_json.empty()) {   // 1.2.6: the Media panel's bins
        json media = json::parse(p.media_json, nullptr, false);
        if (media.is_object()) {
            // Each clip as the shot's sources are: absolute, plus relative to the project's folder when it
            // is under it, so a project moved with its media (another drive, another machine) finds them.
            if (media.contains("clips") && media["clips"].is_array())
                for (auto& c : media["clips"])
                    if (c.is_object() && c.contains("path") && c["path"].is_string()) {
                        const json pj = path_json(from_utf8(c["path"].get<std::string>()), base);
                        if (pj.contains("relative")) c["relative"] = pj["relative"];
                    }
            j["media"] = media;
        }
    }
    if (!p.grade.clean_skies) j["grade"]["clean_skies"] = false;   // 1.5: only when off, so older projects read the same
    if (p.grade.reflection.enabled) {   // 1.5 (5 Dec 2026): only when on, so older projects read the same
        const ReflectionState& r = p.grade.reflection;
        j["grade"]["reflection"] = {{"window", {{"shape", r.window.free ? "free" : r.window.ellipse ? "ellipse" : "rectangle"}, {"cx", r.window.cx},
                                                {"cy", r.window.cy}, {"w", r.window.w}, {"h", r.window.h},
                                                {"angle", r.window.angle_deg}, {"feather", r.window.feather}}},
                                    {"amount", r.amount}, {"glass", r.glass}, {"glass_falloff", r.glass_falloff}, {"view", r.view}};
        if (r.full_removal) j["grade"]["reflection"]["full_removal"] = true;
        if (!r.keys.empty()) {   // 1.5 (10 Dec 2026): only with keys
            json keys = json::array();
            for (const ReflectionKey& k : r.keys) {
                json kj = {{"frame", k.frame}, {"cx", k.window.cx}, {"cy", k.window.cy}, {"w", k.window.w}, {"h", k.window.h},
                           {"angle", k.window.angle_deg}, {"feather", k.window.feather}, {"amount", k.amount}};
                if (r.window.free) kj["points"] = reflection_points_json(k.window.points);   // 10 Dec 2026
                keys.push_back(std::move(kj));
            }
            j["grade"]["reflection"]["keys"] = std::move(keys);
        }
        if (r.window.free) {   // 10 Dec 2026: a free shape (only then, so older projects read the same)
            j["grade"]["reflection"]["window"]["smooth"] = r.window.smooth;
            j["grade"]["reflection"]["window"]["points"] = reflection_points_json(r.window.points);
        }
    }
    if (p.grade.region.enabled)   // spec rev 2: only when on, so older projects read the same
        j["grade"]["reconstruction_region"] = json::parse(reconstruction_region_json(p.grade.region));
    else if (!(p.grade.region == ReconstructionRegion{}))
        j["grade"]["inactive_luminance_range"] = json::parse(reconstruction_region_json(p.grade.region));
    if (p.grade.headroom_policy != HeadroomPolicy::Disabled) {
        j["decode"] = {{"headroom_policy", headroom_policy_id(p.grade.headroom_policy)}};
        j["deliver"]["settle_grain"] = p.settle_grain;
    }
    if (p.exr_input != "linear_rec709") j["shot"]["exr_input"] = p.exr_input;   // 29 Nov 2026
    return j.dump(2) + "\n";
}

Result<Project> parse_project(const std::string& text, const fs::path& project_file, ProjectReadSupport support) {
    json j;
    try {
        j = json::parse(text);
    } catch (const json::exception& e) {
        return make_error(ErrorCode::ParseError, "This is not a RUDRA project.", e.what());
    }
    if (!j.is_object() || !j.contains("rudra_project"))
        return make_error(ErrorCode::ParseError, "This is not a RUDRA project.", project_file.string());
    if (!j["rudra_project"].is_number_integer() || j["rudra_project"] < 1)
        return make_error(ErrorCode::ParseError, "This is not a RUDRA project.", project_file.string());
    if (j["rudra_project"] > kProjectVersion)
        return make_error(ErrorCode::ContractMismatch,
                          "This project was saved by a newer RUDRA (project version " + j["rudra_project"].dump() +
                              "); update RUDRA to open it.",
                          project_file.string());
    const int version = j["rudra_project"].get<int>();
    const fs::path base = project_file.parent_path();
    Project p;
    try {
        if (j.contains("headroom_policy"))
            return make_error(ErrorCode::ContractMismatch, "Headroom policy must be in a version 2 project's decode settings");
        if (version == 1 && j.contains("decode") && j["decode"].contains("headroom_policy"))
            return make_error(ErrorCode::ContractMismatch, "Headroom policy requires project version 2");
        if (version == 2) {
            const auto policy = parse_headroom_policy(j.at("decode").at("headroom_policy").get<std::string>());
            if (!policy || *policy != HeadroomPolicy::Bt1886V1)
                return make_error(ErrorCode::Unsupported, "Unknown or disabled headroom policy in version 2 project");
            if (support != ProjectReadSupport::HeadroomV1)
                return make_error(ErrorCode::Unsupported, "This rendering path does not yet support headroom projects; the project was not opened");
            p.grade.headroom_policy = *policy;
            p.settle_grain = j.at("deliver").at("settle_grain").get<bool>();
        }
        p.app_version = j.value("app_version", std::string());
        if (j.contains("timeline") && j["timeline"].is_object()) p.timeline_json = j["timeline"].dump();   // 1.5
        if (j.contains("media") && j["media"].is_object()) {   // 1.2.6: the Media panel's bins
            json media = j["media"];
            if (media.contains("clips") && media["clips"].is_array())
                for (auto& c : media["clips"])
                    if (c.is_object() && c.contains("path")) {
                        c["path"] = utf8(path_from(c, base));   // the relative one when it is there, else as written
                        c.erase("relative");
                    }
            p.media_json = media.dump();
        }
        const json& shot = j.value("shot", json::object());
        p.source_kind = shot.value("kind", std::string());
        for (const auto& s : shot.value("sources", json::array())) p.sources.push_back(path_from(s, base));
        p.frame = shot.value("frame", 0);
        p.exr_input = shot.value("exr_input", std::string("linear_rec709"));
        const json& model = j.value("model", json::object());
        if (model.contains("package") && !model["package"].is_null()) p.package = path_from(model["package"], base);
        p.backend = model.value("backend", std::string());
        p.use_model = model.value("use", false);
        const json& g = j.value("grade", json::object());
        p.grade.mode = g.value("mode", std::string("all"));
        p.grade.strength = g.value("strength", 1.0);
        p.grade.preserve = g.value("preserve", true);
        if (g.contains("regions")) {
            p.grade.regions.clear();
            for (const auto& r : g["regions"])
                p.grade.regions.push_back({r.value("label", std::string()), r.value("low_nits", 0.0),
                                           r.value("high_nits", 0.0), r.value("ev", 0.0)});
        }
        p.grade.source = g.value("source", std::string("unknown"));
        for (const auto& c : g.value("calibration", json::array()))
            p.grade.calibration.push_back({c.value("code", 0), c.value("nits", 0.0)});
        if (g.contains("reference") && !g["reference"].is_null()) p.grade.reference = reference_from(g["reference"]);
        if (g.contains("masks") && g["masks"].is_string()) p.masks_file = g["masks"].get<std::string>();
        if (version == 2 && g.contains("masks") && !g["masks"].is_null() && !g["masks"].is_string())
            return make_error(ErrorCode::ParseError, "Invalid headroom project's painted-mask reference");
        p.grade.clip_fill = g.value("clip_fill", true);   // projects before 12 Oct 2026: on, the default
        p.grade.highlight_detail = g.value("highlight_detail", 1.0);   // projects before 9 Nov 2026: off
        p.grade.clean_skies = g.value("clean_skies", true);   // projects before 1.5: on, the default
        if (g.contains("reflection") && g["reflection"].is_object()) {   // 1.5 (5 Dec 2026)
            const json& rj = g["reflection"];
            ReflectionState& r = p.grade.reflection;
            r.enabled = true;
            if (rj.contains("window") && rj["window"].is_object()) {
                const json& w = rj["window"];
                r.window.ellipse = w.value("shape", std::string("ellipse")) != "rectangle";
                r.window.free = w.value("shape", std::string("ellipse")) == "free";   // 10 Dec 2026
                if (r.window.free) {
                    r.window.ellipse = false;
                    r.window.smooth = w.value("smooth", true);
                    r.window.points = reflection_points_from_json(w);
                }
                r.window.cx = w.value("cx", 0.5f), r.window.cy = w.value("cy", 0.5f);
                r.window.w = w.value("w", 0.4f), r.window.h = w.value("h", 0.4f);
                r.window.angle_deg = w.value("angle", 0.0f), r.window.feather = w.value("feather", 0.03f);
            }
            r.amount = rj.value("amount", 1.0);
            r.glass = rj.value("glass", false);
            r.full_removal = rj.value("full_removal", false);
            r.glass_falloff = rj.value("glass_falloff", 2.0);
            r.view = rj.value("view", std::string("picture"));
            if (!reflection_window_error(r.window).empty() || !std::isfinite(r.amount) || r.amount < 0.0 || r.amount > 1.0 ||
                !std::isfinite(r.glass_falloff) || r.glass_falloff < 0.0 || r.glass_falloff > 6.0 ||
                (r.view != "picture" && r.view != "base" && r.view != "specular"))
                return make_error(ErrorCode::ParseError, "Invalid project reflection");
            if (rj.contains("keys") && rj["keys"].is_array()) {   // 1.5 (10 Dec 2026)
                for (const json& kj : rj["keys"]) {
                    if (!kj.is_object()) return make_error(ErrorCode::ParseError, "Invalid project reflection key");
                    ReflectionKey k;
                    k.frame = kj.value("frame", 0);
                    k.window.ellipse = r.window.ellipse;
                    k.window.free = r.window.free, k.window.smooth = r.window.smooth;   // 10 Dec 2026
                    if (k.window.free) k.window.points = kj.contains("points") ? reflection_points_from_json(kj) : r.window.points;
                    k.window.cx = kj.value("cx", 0.5f), k.window.cy = kj.value("cy", 0.5f);
                    k.window.w = kj.value("w", 0.4f), k.window.h = kj.value("h", 0.4f);
                    k.window.angle_deg = kj.value("angle", 0.0f), k.window.feather = kj.value("feather", 0.03f);
                    k.amount = kj.value("amount", 1.0);
                    if (k.frame < 0 || !reflection_window_error(k.window).empty() || !std::isfinite(k.amount) || k.amount < 0.0 ||
                        k.amount > 1.0)
                        return make_error(ErrorCode::ParseError, "Invalid project reflection key");
                    r.keys.push_back(k);
                }
                sort_reflection_keys(r.keys);
            }
        }
        if (!std::isfinite(p.grade.highlight_detail) || p.grade.highlight_detail < kHighlightDetailMin ||
            p.grade.highlight_detail > kHighlightDetailMax)
            return make_error(ErrorCode::ParseError, "Invalid project highlight_detail");
        p.grade.exposure_ev = g.value("exposure_ev", 0.0);   // projects before 13 Oct 2026: none
        if (g.contains("reconstruction_region") && !g["reconstruction_region"].is_null()) {
            auto rr = reconstruction_region_from_json(g["reconstruction_region"].dump());
            if (!rr) return make_error(ErrorCode::ParseError, "This RUDRA project is damaged (reconstruction region).",
                                       rr.error().message);
            p.grade.region = *rr;
        } else if (g.contains("inactive_luminance_range")) {
            auto rr = reconstruction_region_from_json(g["inactive_luminance_range"].dump());
            if (!rr) return make_error(ErrorCode::ParseError, "Invalid inactive luminance range", rr.error().message);
            p.grade.region = *rr;
            p.grade.region.enabled = false;
        }
        for (const auto& c : g.value("clip_peaks", json::array()))
            p.grade.clip_peaks.push_back({c.value("x", 0.5), c.value("y", 0.5), c.value("nits", 0.0)});
        const json& view = j.value("view", json::object());
        p.peak_ev = view.value("peak_ev", 0.0);
        const json& d = j.value("deliver", json::object());
        p.anchor = d.value("anchor", true);
        p.anchor_knee = d.value("anchor_knee", 0.9);
        p.carry_chroma = d.value("carry_chroma", true);
        p.container = d.value("container", std::string("aces"));
    } catch (const json::exception& e) {
        return make_error(ErrorCode::ParseError, "This RUDRA project is damaged.", e.what());
    }
    if (p.grade.headroom_policy != HeadroomPolicy::Disabled) {
        if (auto valid = validate_headroom_project(p); !valid) return valid.error();
    }
    // What the window indexes or switches on must be in range: a hand-edited
    // file is refused rather than drawn out of bounds.
    auto damaged = [&](const std::string& what) {
        return make_error(ErrorCode::ParseError, "This RUDRA project is damaged (" + what + ").", project_file.string());
    };
    const auto& modes = {"all", "highlights", "shadows", "off"};
    if (std::find(modes.begin(), modes.end(), p.grade.mode) == modes.end()) return damaged("mode " + p.grade.mode);
    if (!parse_source_curve(p.grade.source)) return damaged("source " + p.grade.source);
    // A slot nobody has clicked yet is code -1 (Session::set_calibration).
    for (const auto& c : p.grade.calibration)
        if (c.code < -1 || c.code > 255 || !(c.nits >= 0.0)) return damaged("a calibration point");
    if (p.grade.calibration.size() > 16) return damaged("the calibration");
    // The ranges the controls have; a hand-edited value outside them is pulled in.
    auto finite_or = [](double v, double fallback) { return std::isfinite(v) ? v : fallback; };
    p.grade.strength = std::clamp(finite_or(p.grade.strength, 1.0), 0.0, 2.0);
    p.grade.exposure_ev = std::clamp(finite_or(p.grade.exposure_ev, 0.0), kExposureMin, kExposureMax);
    p.peak_ev = std::clamp(finite_or(p.peak_ev, 0.0), -1.0, 5.0);
    p.anchor_knee = std::clamp(finite_or(p.anchor_knee, 0.9), 0.5, 0.99);
    for (auto& r : p.grade.regions) r.ev = std::clamp(finite_or(r.ev, 0.0), -4.0, 4.0);
    if (p.grade.clip_peaks.size() > 64) return damaged("the clipped peaks");
    for (auto& c : p.grade.clip_peaks) {
        if (!std::isfinite(c.x) || !std::isfinite(c.y) || !std::isfinite(c.nits)) return damaged("a clipped peak");
        c.x = std::clamp(c.x, 0.0, 1.0);
        c.y = std::clamp(c.y, 0.0, 1.0);
        c.nits = std::clamp(c.nits, 0.0, 10000.0);
    }
    if (p.container != "aces" && p.container != "linear" && p.container != "acescg" && p.container != "rec709")
        return damaged("container " + p.container);
    if (!p.grade.reference.empty() &&
        (p.grade.reference.target_log2_nits.size() != 256 || p.grade.reference.samples_per_code.size() != 256))
        return damaged("the reference fit");
    if (p.source_kind != "" && p.source_kind != "folder" && p.source_kind != "movie" && p.source_kind != "files")
        return damaged("shot kind " + p.source_kind);
    if (!exr_input_from_id(p.exr_input)) return damaged("EXR colourspace " + p.exr_input);
    if (p.frame < 0) p.frame = 0;
    return p;
}

Result<fs::path> save_project(const fs::path& path_in, const Project& p) {
    fs::path path = path_in;
    if (path.extension() != kProjectSuffix) path += kProjectSuffix;
    if (p.grade.headroom_policy != HeadroomPolicy::Disabled) {
        // Validate before creating folders, touching masks, or replacing a save.
        if (auto valid = validate_headroom_project(p, true); !valid) return valid.error();
    }
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    const std::string text = project_json(p, path);
    // The masks go to a temporary file first and take their place only once
    // the project has: a save that fails leaves the old project and its old
    // masks as they were.
    const fs::path masks = project_masks_path(path);
    fs::path masks_tmp = masks;
    masks_tmp += ".tmp";
    const bool has_masks = p.grade.masks && !p.grade.masks->empty();
    if (has_masks) {
        if (auto w = write_mask_set(masks_tmp, *p.grade.masks); !w) {
            fs::remove(masks_tmp, ec);
            return w.error();
        }
    }
    auto drop_tmp = [&] { if (has_masks) fs::remove(masks_tmp, ec); };
    // The old masks step aside (and come back if the project cannot be
    // written), so a project never sits beside masks from another save: a
    // failure after the project is in place reads as "masks missing", never
    // as the previous save's masks.
    fs::path masks_old = masks;
    masks_old += ".old";
    bool moved_old = false;
    if (fs::is_regular_file(masks, ec)) {
        fs::remove(masks_old, ec);
        fs::rename(masks, masks_old, ec);
        moved_old = !ec;
    }
    auto restore_old = [&] {
        if (moved_old) fs::rename(masks_old, masks, ec);
    };
    // Atomic: a crash mid-save leaves the previous project, never half of one.
    fs::path tmp = path;
    tmp += ".tmp";
    errno = 0;
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) {
            const int err = errno;
            drop_tmp();
            restore_old();
            return make_error(ErrorCode::IoError, "The project could not be saved (" + io_failure_reason(tmp, err, text.size()) + ").",
                              path.string());
        }
        f.write(text.data(), std::streamsize(text.size()));
        f.close();
        if (!f) {
            const int err = errno;
            const std::string reason = io_failure_reason(tmp, err, text.size());
            fs::remove(tmp, ec);
            drop_tmp();
            restore_old();
            return make_error(ErrorCode::IoError, "The project could not be saved (" + reason + ").", path.string());
        }
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        const std::string reason = ec.message();
        fs::remove(tmp, ec);
        drop_tmp();
        restore_old();
        return make_error(ErrorCode::IoError, "The project could not be saved (" + reason + ").", path.string());
    }
    if (moved_old) fs::remove(masks_old, ec);
    if (has_masks) {
        fs::rename(masks_tmp, masks, ec);
        if (ec) {
            const std::string reason = ec.message();
            fs::remove(masks_tmp, ec);
            return make_error(ErrorCode::IoError, "The project was saved but its painted masks were not (" + reason + ").",
                              masks.string());
        }
    }
    return path;
}

Result<Project> load_project(const fs::path& path, ProjectReadSupport support) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return make_error(ErrorCode::NotFound, "The project could not be opened.", path.string());
    std::stringstream ss;
    ss << f.rdbuf();
    auto p = parse_project(ss.str(), path, support);
    if (!p) return p;
    if (!p->masks_file.empty()) {
        // The one the project's own name gives, else the name it stored (a
        // bare file name beside it: a project renamed in Explorer or Finder).
        // Own name first: a session kept aside as previous-session.rudra still
        // stores last-session's name, which the next autosave reuses.
        std::error_code ec;
        fs::path masks = project_masks_path(path);
        const fs::path stored = from_utf8(p->masks_file);
        if (!fs::is_regular_file(masks, ec) && stored.has_filename() && stored == stored.filename())
            masks = path.parent_path() / stored;
        if (!fs::is_regular_file(masks, ec)) {
            if (p->grade.headroom_policy != HeadroomPolicy::Disabled)
                return make_error(ErrorCode::NotFound, "Headroom project's painted masks are missing; refusing a changed grade", masks.string());
            p->notes.push_back("the painted masks (" + p->masks_file + ") are missing; the grade opens without them");
        } else if (auto m = read_mask_set(masks); !m) {
            if (p->grade.headroom_policy != HeadroomPolicy::Disabled)
                return make_error(ErrorCode::ParseError, "Headroom project's painted masks could not be read", m.error().message);
            p->notes.push_back("the painted masks could not be read (" + m.error().message + "); the grade opens without them");
        } else {
            p->grade.masks = std::make_shared<const MaskSet>(std::move(*m));
        }
    }
    if (p->grade.headroom_policy != HeadroomPolicy::Disabled) {
        if (auto valid = validate_headroom_project(*p, true); !valid) return valid.error();
    }
    return p;
}

}  // namespace rudra
