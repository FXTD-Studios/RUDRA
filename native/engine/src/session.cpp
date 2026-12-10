#include "rudra/engine/session.hpp"

#include "rudra/core/js_format.hpp"
#include "rudra/engine/actions.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <string>

namespace rudra {
namespace {

constexpr double kPageDiffuseWhite = 203.0;   // DIFFUSE_WHITE in app.js
constexpr std::size_t kUndoDepth = 60;   // pushUndo keeps the last 60


// Math.pow(2, e) for the peak slider's steps. The slider moves in halves, and
// 2^(n/2) is a power of two times sqrt(2) for odd n: exact, where a library
// pow may differ from V8's in the last place.
double pow2(double e) {
    const double twice = e * 2.0;
    if (twice == std::floor(twice) && std::abs(twice) < 2048.0) {
        const long long n = static_cast<long long>(twice);
        const long long whole = n >= 0 ? n / 2 : -((-n + 1) / 2);
        const bool half = (n - 2 * whole) != 0;
        return std::ldexp(half ? std::sqrt(2.0) : 1.0, int(whole));
    }
    return std::pow(2.0, e);
}

void append_string(std::string& out, std::string_view s) {
    out += '"';
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            default: out += c;
        }
    }
    out += '"';
}

RecoveryMode recovery(std::string_view m) {
    if (m == "highlights") return RecoveryMode::Highlights;
    if (m == "shadows") return RecoveryMode::Shadows;
    if (m == "off") return RecoveryMode::Off;
    return RecoveryMode::All;
}

}  // namespace

std::vector<RegionState> default_regions() {
    return {{"highlights", 400.0, 2000.0, 0.0}, {"speculars", 2000.0, 8000.0, 0.0}, {"shadows", 0.05, 12.0, 0.0}};
}

Session::Session(SourceSupport support) : source_support_(support) { grade.regions = default_regions(); }

Result<void> Session::accepts(HeadroomPolicy policy) const {
    if (headroom_policy_id(policy).empty())
        return make_error(ErrorCode::Unsupported, "Unknown headroom source policy");
    if (policy != HeadroomPolicy::Disabled && source_support_ != SourceSupport::HeadroomV1)
        return make_error(ErrorCode::Unsupported, "This session does not support headroom preservation yet");
    return {};
}

Result<void> Session::set_headroom_policy(HeadroomPolicy policy) {
    if (auto valid = accepts(policy); !valid) return valid.error();
    if (grade.headroom_policy == policy) return {};
    push_undo();
    grade.headroom_policy = policy;
    notify(Grade);
    return {};
}

double Session::display_nits() const { return kPageDiffuseWhite * pow2(peak_ev); }

std::string Session::params_json() const {
    std::string o = "{\"strength\":" + js_number(grade.strength) + ",\"display_nits\":" + js_number(display_nits()) +
                    ",\"recovery_mode\":";
    append_string(o, grade.mode);
    o += ",\"preserve_outside\":";
    o += grade.preserve ? "true" : "false";
    o += ",\"regions\":[";
    for (std::size_t i = 0; i < grade.regions.size(); ++i) {
        const auto& r = grade.regions[i];
        if (i) o += ',';
        o += "{\"label\":";
        append_string(o, r.label);
        o += ",\"low_nits\":" + js_number(r.low_nits) + ",\"high_nits\":" + js_number(r.high_nits) +
             ",\"ev\":" + js_number(r.ev) + "}";
    }
    o += "],\"region_softness_stops\":1,\"tile_size\":0,\"tile_overlap\":64,\"max_side\":1600";
    if (grade.source != "unknown") {
        o += ",\"source_curve\":";
        append_string(o, grade.source);
    }
    if (grade.exposure_ev != 0.0) o += ",\"exposure_ev\":" + js_number(grade.exposure_ev);
    if (grade.highlight_detail != 1.0) o += ",\"highlight_detail\":" + js_number(grade.highlight_detail);
    if (grade.headroom_policy != HeadroomPolicy::Disabled) {
        o += ",\"headroom_policy\":";
        append_string(o, headroom_policy_id(grade.headroom_policy));
    }
    const auto cal = calibration_points();
    if (!cal.empty() && grade.reference.empty()) {
        o += ",\"calibration\":[";
        for (std::size_t i = 0; i < cal.size(); ++i) {
            if (i) o += ',';
            o += "{\"code\":" + std::to_string(cal[i].code) + ",\"nits\":" + js_number(cal[i].nits) + "}";
        }
        o += "]";
    }
    if (!grade.reference.empty()) o += ",\"reference\":" + reference_fit_json(grade.reference);
    if (grade.masks && !grade.masks->empty()) {
        o += ",\"masks\":[";
        bool first = true;
        for (int b : grade.masks->bands()) {
            if (!first) o += ',';
            first = false;
            o += std::to_string(b);
        }
        o += "]";
    }
    o += "}";
    return o;
}

CompositeParams Session::composite_params() const {
    CompositeParams p;
    p.mode = recovery(grade.mode);
    p.strength = float(grade.strength);
    p.preserve_outside = grade.preserve;
    for (const auto& r : grade.regions) p.regions.push_back({r.low_nits, r.high_nits, r.ev});
    p.region_softness_stops = 1.0;
    p.source = source_curve();
    p.own_codes = own_codes_;   // 24 Nov 2026
    p.calibration = grade.reference.empty() ? calibration_points() : std::vector<CalibrationPoint>{};
    p.reference = grade.reference;
    if (grade.masks && !grade.masks->empty()) p.masks = grade.masks;
    p.exposure_ev = grade.exposure_ev;
    p.region = grade.region;
    return p;
}

// ---- painted masks (3.3) ---------------------------------------------------

void Session::arm_mask(int band) {
    const int next = band >= 0 && band < kMaxMaskBands && band < int(grade.regions.size()) ? band : -1;
    if (next == paint_band_) return;
    paint_band_ = next;
    in_stroke_ = false;
    notify(View);
}

void Session::set_brush(const Brush& brush) {
    brush_ = brush;
    brush_.size_px = std::clamp(brush_.size_px, 2.0, 2000.0);
    brush_.softness = std::clamp(brush_.softness, 0.0, 1.0);
    brush_.flow = std::clamp(brush_.flow, 0.01, 1.0);
    notify(View);
}

void Session::stroke_begin() {
    if (paint_band_ < 0 || in_stroke_) return;
    push_undo();
    in_stroke_ = true;
}

void Session::stroke(int width, int height, double x0, double y0, double x1, double y1, bool erase) {
    if (paint_band_ < 0 || width <= 0 || height <= 0) return;
    if (!in_stroke_) stroke_begin();
    auto next = std::make_shared<MaskSet>();
    if (grade.masks && grade.masks->width == width && grade.masks->height == height) *next = *grade.masks;
    next->width = width;
    next->height = height;
    // Copy on write: the stroke's plane is the only one copied.
    auto plane = next->planes[std::size_t(paint_band_)] ? std::make_shared<MaskPlane>(*next->planes[std::size_t(paint_band_)])
                                                         : empty_plane(width, height);
    Brush b = brush_;
    b.erase = erase;
    paint_stroke(*plane, width, height, x0, y0, x1, y1, b);
    next->planes[std::size_t(paint_band_)] = std::move(plane);
    grade.masks = std::move(next);
    notify(Grade);
}

void Session::stroke_end() { in_stroke_ = false; }

void Session::invert_mask() {
    if (paint_band_ < 0 || !grade.masks || !grade.masks->has(paint_band_)) return;
    push_undo();
    auto next = std::make_shared<MaskSet>(*grade.masks);
    auto plane = std::make_shared<MaskPlane>(*next->planes[std::size_t(paint_band_)]);
    invert_plane(*plane);
    next->planes[std::size_t(paint_band_)] = std::move(plane);
    grade.masks = std::move(next);
    notify(Grade);
}

void Session::clear_mask(int band) {
    if (!grade.masks || !grade.masks->has(band)) return;
    push_undo();
    auto next = std::make_shared<MaskSet>(*grade.masks);
    next->planes[std::size_t(band)].reset();
    grade.masks = next->empty() ? nullptr : std::move(next);
    notify(Grade);
}

void Session::clear_masks() {
    if (!grade.masks || grade.masks->empty()) return;
    push_undo();
    grade.masks.reset();
    notify(Grade);
}

void Session::set_reference(ReferenceFit fit) {
    if (fit.empty() || fit == grade.reference) return;
    push_undo();
    grade.reference = std::move(fit);
    grade.calibration.clear();
    notify(Grade);
}

void Session::clear_reference() {
    if (grade.reference.empty()) return;
    push_undo();
    grade.reference = ReferenceFit{};
    notify(Grade);
}

std::vector<CalibrationPoint> Session::calibration_points() const {
    std::vector<CalibrationPoint> out;
    for (const auto& c : grade.calibration)
        if (c.nits > 0.0 && c.code >= 0 && c.code <= 255) out.push_back(c);
    return out;
}

void Session::set_calibration(int slot, int code, double nits) {
    if (slot < 0 || slot >= kMaxCalibrationPoints) return;
    std::vector<CalibrationPoint> next = grade.calibration;
    // A slot nobody has clicked yet has code -1: nits typed there are kept but
    // make no point until a click gives them a code.
    if (next.size() < std::size_t(kMaxCalibrationPoints)) next.resize(std::size_t(kMaxCalibrationPoints), CalibrationPoint{-1, 0.0});
    CalibrationPoint& p = next[std::size_t(slot)];
    if (code >= 0) p.code = std::clamp(code, 0, 255);
    p.nits = nits > 0.0 ? nits : 0.0;
    if (next == grade.calibration) return;
    push_undo();
    grade.calibration = std::move(next);
    notify(Grade);
}

void Session::clear_calibration() {
    if (calibration_points().empty() && grade.calibration.empty()) return;
    push_undo();
    grade.calibration.clear();
    notify(Grade);
}

SourceCurve Session::source_curve() const {
    return parse_source_curve(grade.source).value_or(SourceCurve::Unknown);
}

void Session::notify(std::uint32_t what) const {
    if (changed_) changed_(what);
}

void Session::push_undo() {
    undo_.push_back(grade);
    while (undo_.size() > kUndoDepth) undo_.erase(undo_.begin());
    redo_.clear();
}

void Session::restore(const GradeSnapshot& s) {
    grade = s;
    notify(Grade);
}

void Session::undo() {
    if (undo_.empty()) return;   // "nothing to undo"
    redo_.push_back(grade);
    GradeSnapshot s = undo_.back();
    undo_.pop_back();
    restore(s);
}

void Session::redo() {
    if (redo_.empty()) return;
    undo_.push_back(grade);
    GradeSnapshot s = redo_.back();
    redo_.pop_back();
    restore(s);
}

void Session::set_mode(std::string_view mode) {
    if (grade.mode == mode) return;
    push_undo();
    grade.mode = std::string(mode);
    notify(Grade);
}

void Session::nudge_strength(double delta) {
    push_undo();
    grade.strength = std::max(0.0, std::min(2.0, js_round((grade.strength + delta) * 100.0) / 100.0));
    notify(Grade);
}

void Session::strength_press() { push_undo(); }

void Session::strength_input(double value) {
    grade.strength = value;
    notify(Grade);
}

void Session::exposure_press() { push_undo(); }

void Session::exposure_input(double ev) {
    grade.exposure_ev = std::isfinite(ev) ? std::clamp(ev, kExposureMin, kExposureMax) : 0.0;
    notify(Grade);
}

void Session::nudge_exposure(double delta) {
    push_undo();
    exposure_input(js_round((grade.exposure_ev + delta) * 3.0) / 3.0);   // in thirds of a stop
}

void Session::reset_exposure() {
    if (grade.exposure_ev == 0.0) return;
    push_undo();
    exposure_input(0.0);
}

void Session::highlight_detail_press() { push_undo(); }

void Session::highlight_detail_input(double gain) {
    grade.highlight_detail = std::isfinite(gain) ? std::clamp(gain, kHighlightDetailMin, kHighlightDetailMax) : 1.0;
    notify(Grade);
}

void Session::peak_input(double ev) {
    peak_ev = ev;
    notify(Peak);
}

void Session::toggle_preserve() {
    push_undo();
    grade.preserve = !grade.preserve;
    notify(Grade);
}

namespace {
ReconstructionRegion clamped_region(ReconstructionRegion r) {
    auto c = [](float v, float lo, float hi, float d) { return std::isfinite(v) ? std::clamp(v, lo, hi) : d; };
    const ReconstructionRegion d;
    r.highlight_from = c(r.highlight_from, 0.0f, 1.0f, d.highlight_from);
    r.shadow_below = c(r.shadow_below, 0.0f, 1.0f, d.shadow_below);
    r.band_low = c(r.band_low, 0.0f, 1.0f, d.band_low);
    r.band_high = c(r.band_high, 0.0f, 1.0f, d.band_high);
    r.highlight_softness = c(r.highlight_softness, 0.0f, 0.5f, d.highlight_softness);
    r.shadow_softness = c(r.shadow_softness, 0.0f, 0.5f, d.shadow_softness);
    r.band_softness = c(r.band_softness, 0.0f, 0.5f, d.band_softness);
    r.highlight_strength = c(r.highlight_strength, 0.0f, 2.0f, d.highlight_strength);
    r.shadow_strength = c(r.shadow_strength, 0.0f, 2.0f, d.shadow_strength);
    if (!(r.band_low < r.band_high)) {   // keep a band at least 0.01 wide
        r.band_high = std::min(1.0f, r.band_low + 0.01f);
        r.band_low = r.band_high - 0.01f;
    }
    return r;
}
}  // namespace

void Session::region_press() { push_undo(); }

void Session::region_input(const ReconstructionRegion& r) {
    grade.region = clamped_region(r);
    notify(Grade);
}

void Session::set_region_enabled(bool on) {
    if (grade.region.enabled == on) return;
    push_undo();
    grade.region.enabled = on;
    notify(Grade);
}

void Session::reset_recon() {
    push_undo();
    grade.mode = "all";
    grade.strength = 1.0;
    grade.preserve = true;
    grade.exposure_ev = 0.0;
    grade.highlight_detail = 1.0;
    grade.region = ReconstructionRegion{};
    notify(Grade);
}

void Session::reset_regions() {
    push_undo();
    grade.regions = default_regions();
    notify(Grade);
}

void Session::set_source(std::string_view id) {
    if (grade.source == id || !parse_source_curve(id)) return;
    push_undo();
    grade.source = std::string(id);
    notify(Grade);
}

void Session::set_own_codes(bool on) {
    if (own_codes_ == on) return;
    own_codes_ = on;
    notify(Grade);   // the baseline, the anchor's target and the viewer follow
}

void Session::set_container(std::string_view kind) {
    container = std::string(kind);
    notify(Delivery);
}

void Session::toggle_wipe() {
    wipe = wipe ? std::nullopt : std::optional<double>(0.5);
    flip_held = false;
    notify(Wipe | Flip);
}

void Session::set_wipe(double x) {
    wipe = std::max(0.0, std::min(1.0, x));
    notify(Wipe);
}

void Session::set_show(std::string_view source) {
    show = std::string(source);
    wipe.reset();
    notify(View | Wipe);
}

void Session::set_view_layer(int layer) {
    view_layer = layer;
    notify(View);
}

void Session::toggle_changes() {
    show_changes = !show_changes;
    notify(View);
}

namespace {
bool viewer_source(std::string_view s) {
    // 1.5 Step 18: the SDR as graded; 10 Dec 2026: "sdr_203", the plain SDR at 203 nits
    return s == "model" || s == "baseline" || s == "sdr" || s == "sdr_graded" || s == "sdr_203";
}
}  // namespace

void Session::set_view_ev(double ev) {
    ev = std::max(-10.0, std::min(10.0, ev));
    if (ev == view_ev) return;
    if (ev != 0.0) last_view_ev_ = ev;
    view_ev = ev;
    notify(View);
}

void Session::nudge_view_ev(double delta) { set_view_ev(std::round((view_ev + delta) * 10.0) / 10.0); }

void Session::toggle_view_ev() {
    if (view_ev != 0.0) {
        last_view_ev_ = view_ev;
        view_ev = 0.0;
    } else {
        view_ev = last_view_ev_;
    }
    notify(View);
}

void Session::set_view_gamma(double gamma) {
    gamma = std::max(0.2, std::min(5.0, gamma));
    if (gamma == view_gamma) return;
    view_gamma = gamma;
    notify(View);
}

void Session::reset_viewer() {
    if (viewer_neutral()) return;
    if (view_ev != 0.0) last_view_ev_ = view_ev;
    view_ev = 0.0;
    view_gamma = 1.0;
    notify(View);
}

void Session::set_wipe_sources(std::string_view left, std::string_view right) {
    if (!viewer_source(left) || !viewer_source(right)) return;
    wipe_left = std::string(left);
    wipe_right = std::string(right);
    if (!wipe) wipe = 0.5;
    notify(View | Wipe);
}

void Session::flip_ab() {
    if (wipe) {
        std::swap(wipe_left, wipe_right);
        notify(View | Wipe);
        return;
    }
    show = show == wipe_right ? wipe_left : wipe_right;
    notify(View);
}

void Session::toggle_clamp_zebra() {
    clamp_zebra = !clamp_zebra;
    notify(View);
}

void Session::toggle_clip_zebra() {
    clip_zebra = !clip_zebra;
    notify(View);
}

void Session::toggle_anchor() {
    anchor = !anchor;
    notify(Delivery);
}

void Session::set_anchor_knee(double knee) {
    knee = std::max(0.5, std::min(0.99, knee));
    if (knee == anchor_knee) return;
    anchor_knee = knee;
    notify(Delivery);
}

Result<void> Session::load_state(const GradeSnapshot& g, double peak, bool anchor_on, bool carry, double knee,
                                std::string_view container_kind) {
    if (auto valid = accepts(g.headroom_policy); !valid) return valid.error();
    push_undo();
    grade = g;
    peak_ev = peak;
    anchor = anchor_on;
    carry_chroma = carry;
    anchor_knee = std::max(0.5, std::min(0.99, knee));
    container = container_kind == "linear" || container_kind == "acescg" || container_kind == "rec709" ? container_kind : "aces";
    notify(Grade | Peak | Delivery);
    return {};
}

void Session::toggle_carry_chroma() {
    carry_chroma = !carry_chroma;
    notify(Delivery);
}

void Session::toggle_clip_fill() {
    push_undo();
    grade.clip_fill = !grade.clip_fill;
    notify(Grade);
}

void Session::toggle_clean_skies() {
    push_undo();
    grade.clean_skies = !grade.clean_skies;
    notify(Grade);
}

namespace {
ReflectionState clamped(ReflectionState r) {
    auto fin = [](double v, double d) { return std::isfinite(v) ? v : d; };
    r.amount = std::clamp(fin(r.amount, 1.0), 0.0, 1.0);
    r.glass_falloff = std::clamp(fin(r.glass_falloff, 2.0), 0.0, 6.0);
    if (r.view != "picture" && r.view != "base" && r.view != "specular") r.view = "picture";
    ReflectionWindow& w = r.window;
    auto ff = [](float v, float d) { return std::isfinite(v) ? v : d; };
    w.cx = std::clamp(ff(w.cx, 0.5f), -0.5f, 1.5f), w.cy = std::clamp(ff(w.cy, 0.5f), -0.5f, 1.5f);
    w.w = std::clamp(ff(w.w, 0.4f), 0.005f, 2.0f), w.h = std::clamp(ff(w.h, 0.4f), 0.005f, 2.0f);
    w.angle_deg = std::remainder(ff(w.angle_deg, 0.0f), 360.0f);
    w.feather = std::clamp(ff(w.feather, 0.03f), -0.5f, 0.5f);   // 10 Dec 2026: < 0 softens inward
    for (auto& pt : w.points)   // 10 Dec 2026: a free shape's points
        pt = {std::clamp(ff(pt[0], 0.0f), -2.0f, 2.0f), std::clamp(ff(pt[1], 0.0f), -2.0f, 2.0f)};
    if (w.free && w.points.size() < 3) w.points = reflection_points_like(ReflectionWindow{});   // never a shape without points
    if (w.free) w.ellipse = false;   // one rule with the readers (project, master): a free shape is not an ellipse
    for (ReflectionKey& k : r.keys) {   // 1.5 (10 Dec 2026): each key as the window and amount are
        ReflectionState one;
        one.window = k.window, one.amount = k.amount;
        one.window.free = false;        // a key's own points are checked here, the shape is the shot's
        one = clamped(std::move(one));
        k.window = one.window, k.window.ellipse = w.ellipse, k.window.free = w.free, k.window.smooth = w.smooth, k.amount = one.amount;
        if (w.free && k.window.points.size() < 3) k.window.points = w.points;
        if (!w.free) k.window.points.clear();
        k.frame = std::max(k.frame, 0);
    }
    sort_reflection_keys(r.keys);
    return r;
}
}  // namespace

void Session::set_reflection(ReflectionState r) {
    r = clamped(std::move(r));
    if (r == grade.reflection) return;
    push_undo();
    grade.reflection = std::move(r);
    notify(Grade);
}

void Session::reflection_press() { push_undo(); }

void Session::reflection_input(ReflectionState r) {
    r = clamped(std::move(r));
    if (r == grade.reflection) return;
    grade.reflection = std::move(r);
    notify(Grade);
}

void Session::set_clip_peak(double x, double y, double nits) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(nits)) return;
    x = std::clamp(x, 0.0, 1.0);
    y = std::clamp(y, 0.0, 1.0);
    nits = std::clamp(nits, 0.0, 10000.0);
    push_undo();
    auto& peaks = grade.clip_peaks;
    peaks.erase(std::remove_if(peaks.begin(), peaks.end(),
                               [&](const ClipOverride& c) { return std::hypot(c.x - x, c.y - y) < 0.02; }),
                peaks.end());
    if (nits > 0.0) peaks.push_back({x, y, nits});
    notify(Grade);
}

void Session::clear_clip_peaks() {
    if (grade.clip_peaks.empty()) return;
    push_undo();
    grade.clip_peaks.clear();
    notify(Grade);
}

void Session::region_press(int index, double x) {
    if (index < 0 || index >= int(grade.regions.size())) return;
    region_sel = index;
    notify(Grade);   // the row is selected before the drag begins
    drag_ = index;
    drag_x0_ = x;
    drag_ev0_ = grade.regions[std::size_t(index)].ev;
    drag_moved_ = false;
    push_undo();
}

void Session::region_move(double x, bool shift) {
    if (drag_ < 0) return;
    const double step = shift ? 0.002 : 0.01;
    const double value = std::max(-4.0, std::min(4.0, drag_ev0_ + (x - drag_x0_) * step));
    auto& r = grade.regions[std::size_t(drag_)];
    if (std::abs(value - r.ev) < 1e-6) return;
    drag_moved_ = true;
    r.ev = js_round(value * 100.0) / 100.0;
    notify(Grade);
}

void Session::region_release() {
    // A press that never moved leaves no undo step behind.
    if (drag_ >= 0 && !drag_moved_ && !undo_.empty()) undo_.pop_back();
    drag_ = -1;
}

void Session::region_zero(int index) {
    if (index < 0 || index >= int(grade.regions.size())) return;
    push_undo();
    grade.regions[std::size_t(index)].ev = 0.0;
    notify(Grade);
}

void Session::select_region(int index) {
    if (index < 0 || index >= int(grade.regions.size())) return;
    region_sel = index;
    notify(Grade);
}

bool Session::owns(std::string_view a) {
    static const std::string_view mine[] = {"mode-all", "mode-highlights", "mode-shadows", "mode-off", "preserve",
                                            "strength-down", "strength-up", "reset-recon", "reset-regions", "undo",
                                            "exposure-down", "exposure-up", "exposure-reset",
                                            "redo", "container-aces", "container-linear", "wipe",
                                            "rail-left", "rail-right", "scopes"};
    if (a.size() > 7 && a.substr(0, 7) == "source-" && parse_source_curve(a.substr(7))) return true;
    return std::find(std::begin(mine), std::end(mine), a) != std::end(mine);
}

bool Session::run(std::string_view a) {
    if (a == "mode-all") set_mode("all");
    else if (a == "mode-highlights") set_mode("highlights");
    else if (a == "mode-shadows") set_mode("shadows");
    else if (a == "mode-off") set_mode("off");
    else if (a == "preserve") toggle_preserve();
    else if (a == "strength-down") nudge_strength(-0.1);
    else if (a == "strength-up") nudge_strength(0.1);
    else if (a == "reset-recon") reset_recon();
    else if (a == "exposure-down") nudge_exposure(-1.0 / 3.0);
    else if (a == "exposure-up") nudge_exposure(1.0 / 3.0);
    else if (a == "exposure-reset") reset_exposure();
    else if (a == "reset-regions") reset_regions();
    else if (a == "undo") undo();
    else if (a == "redo") redo();
    else if (a == "container-aces") set_container("aces");
    else if (a == "container-linear") set_container("linear");
    else if (a == "wipe") toggle_wipe();
    else if (a.size() > 7 && a.substr(0, 7) == "source-" && parse_source_curve(a.substr(7))) set_source(a.substr(7));
    else if (a == "rail-left") {
        rail_left = !rail_left;
        notify(Window);
    } else if (a == "rail-right") {
        rail_right = !rail_right;
        notify(Window);
    } else if (a == "scopes") {
        scopes_open = !scopes_open;
        notify(Window);
    } else return false;
    return true;
}

std::string Session::key_down(std::string_view k, bool shift, bool modified, bool repeat) {
    if (modified) return {};
    if (k == "b" || k == "B") {
        if (!repeat) {
            flip_held = true;
            notify(Flip);
        }
        return {};
    }
    if (k == "w" || k == "W") {
        toggle_wipe();
        return "wipe";
    }
    if (wipe && (k == "ArrowLeft" || k == "ArrowRight")) {
        const double step = shift ? 0.01 : 0.05;
        wipe = std::max(0.0, std::min(1.0, *wipe + (k == "ArrowRight" ? step : -step)));
        notify(Wipe);
        return {};
    }
    if (k == "Escape") {
        if (wipe) {
            wipe.reset();
            notify(Wipe);
            return {};
        }
        return "escape";   // the app closes a sheet or a menu
    }
    // The page's map, Space and 1 to 4: engine/actions has them.
    std::string act(action_for_key(k));
    if (!act.empty()) run(act);
    return act;
}

void Session::key_up(std::string_view k) {
    if ((k == "b" || k == "B") && flip_held) {
        flip_held = false;
        notify(Flip);
    }
}

}  // namespace rudra
