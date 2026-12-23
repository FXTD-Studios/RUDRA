#pragma once
// The session (Phase 3 step 3): the Studio page's grading state in C++, with
// its undo and redo, and the handlers that change it -- a port of `state`,
// params(), snapshot(), pushUndo(), undo(), redo() and the handlers of the
// mode buttons, the strength and peak sliders, Preserve, the Region EV drag
// and double click, the reset actions, the wipe keys and the keydown map in
// ui/app.js. After the same gestures it gives the same params() JSON, byte
// for byte, and the same undo and redo depths (tests/golden/session, from
// the page itself in headless Chromium, tools/emit_session_golden.py).
//
// No Qt: the app's widgets call these and draw from the state.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rudra/core/clip_fill.hpp"
#include "rudra/core/composite.hpp"
#include "rudra/core/js_format.hpp"
#include "rudra/core/reflection.hpp"
#include "rudra/core/headroom_policy.hpp"
#include "rudra/platform/result.hpp"

namespace rudra {

struct RegionState {
    std::string label;
    double low_nits = 0.0, high_nits = 0.0, ev = 0.0;
};

// The master exposure's range in stops (13 Oct 2026).
inline constexpr double kExposureMin = -3.0, kExposureMax = 3.0;
// The near-clip detail gain's range (9 Nov 2026): 1 is off, 3 the most.
inline constexpr double kHighlightDetailMin = 1.0, kHighlightDetailMax = 3.0;

// The source curve a new session starts on (13 Oct 2026: BT.1886). 1.3.3 (30 Nov 2026, Ahmed's decision): BT.1886
// shoulder, the curve the Source panel suggests for video (core kSuggestedVideoCurve): on FXTD's camera frames in five
// everyday looks it misses the truth by 0.331 stop against plain BT.1886's 0.371 (79 held-out shot-looks), and by
// 0.144 against 0.166 on the ACES 2.1 pipeline (reports/shoulder_rule_1_5_*.md). Plain BT.1886 stays a click away and
// is still better for hard-clipped video (0.074 against 0.091). A saved project keeps the curve it was made with.
inline constexpr std::string_view kDefaultSource = "bt1886_shoulder";

// 1.5 (5 Dec 2026): Reflection in the app (deliver ReflectionRequest): a reflection on glass dimmed inside a window the
// artist draws (automatic detection missed its gate). Off by default; Reflection 1, no Glass and the picture view are
// the master unchanged.
struct ReflectionState {
    bool enabled = false;
    ReflectionWindow window;
    double amount = 1.0;            // 1: the master unchanged, 0: the reflection removed
    bool glass = false;             // follows Exposure like glass
    double glass_falloff = 2.0;     // stops of reflection per stop of exposure taken away
    std::string view = "picture";   // picture, base, specular
    // 1.5 (10 Dec 2026): keys at frames of the shot (core ReflectionKey), sorted; empty: window and amount for the whole
    // shot. With keys, window and amount above are not used for the picture (the window's shape still is).
    std::vector<ReflectionKey> keys;
    bool full_removal = false;
    bool operator==(const ReflectionState&) const = default;
};

// The part of the state undo takes back (snapshot()).
struct GradeSnapshot {
    // Source decoding is part of the grade's identity, including undo/redo.
    // Only explicitly capable sessions may accept the experimental policy.
    HeadroomPolicy headroom_policy = HeadroomPolicy::Disabled;
    std::string mode = "all";
    double strength = 1.0;
    bool preserve = true;
    std::vector<RegionState> regions;
    // Roadmap 3.1: the curve the artist says made the SDR (source_curve.hpp
    // ids). Undone with the grade; "unknown" is the ACES inverse and is left
    // out of params() so every golden before 3.1 reads the same. A session
    // starts on BT.1886, the display decode (13 Oct 2026: it measured best on
    // real SDR, release row R3); a project or request that names none is
    // "unknown", as it was written.
    std::string source = std::string(kDefaultSource);
    // Roadmap 3.2: the artist's anchors over that curve, by slot (black, grey,
    // highlight); a slot with nits 0 is empty. Undone with the grade; left out
    // of params() when every slot is empty.
    std::vector<CalibrationPoint> calibration;
    // Roadmap 3.4: the reference match (core/reference_fit.hpp). Undone with
    // the grade; left out of params() when empty. Loading one clears the
    // anchors: a reference is an anchor at every code.
    ReferenceFit reference;
    // Roadmap 3.3: the painted masks (core/masks.hpp), one stroke one undo
    // step (planes are shared, a stroke copies the one it paints). Left out
    // of params() when none; the data travels as a file with the master.
    std::shared_ptr<const MaskSet> masks;
    // 12 Oct 2026: the clip fill in the analytic reconstruction
    // (core/clip_fill.hpp) and the peaks the artist set on clipped regions.
    // Undone with the grade; not in params() (the Studio has neither).
    bool clip_fill = true;
    std::vector<ClipOverride> clip_peaks;
    // 9 Nov 2026: the clip fill's near-clip detail gain (ClipFillOptions::detail_gain),
    // 1 = off. Undone with the grade; in params() only when not 1.
    double highlight_detail = 1.0;
    // 1.5 (3 Dec 2026), Step 15 clean skies (core/clean_skies.hpp): an 8-bit source debanded before the Source curve
    // in the analytic route, and its 10-bit movie master dithered. On by default; undone with the grade.
    bool clean_skies = true;
    // 13 Oct 2026: the master exposure in stops (CompositeParams::exposure_ev,
    // MasterRequest::exposure_ev), -3 to +3. Undone with the grade; in
    // params() only when not 0 (the page has none).
    double exposure_ev = 0.0;
    // Spec revision 2 (RUDRA 1.1, 5 Nov 2026): the reconstruction region
    // (core/composite.hpp). Undone with the grade; off by default, and then
    // left out of params(), projects and masters.
    ReconstructionRegion region;
    // 1.5 (5 Dec 2026): Reflection in a drawn window (above). Undone with the grade; in projects only when on.
    ReflectionState reflection;
};

// The page's defaultRegions(): highlights 400 to 2 000, speculars 2 000 to
// 8 000, shadows 0.05 to 12 nits, all at 0 EV.
std::vector<RegionState> default_regions();

// js_number (core/js_format.hpp) prints a number as the page's JSON.stringify does.

class Session {
public:
    enum class SourceSupport { LegacyOnly, HeadroomV1 };
    explicit Session(SourceSupport support = SourceSupport::LegacyOnly);
    Result<void> set_headroom_policy(HeadroomPolicy policy);
    // Opens headroom preservation in a session made without it (the artist
    // turns on Keep super-whites). Never closes it: a grade may hold the policy.
    void allow_headroom() { source_support_ = SourceSupport::HeadroomV1; }

    // ---- the state (the page's names) -------------------------------------
    GradeSnapshot grade;              // mode, strength, preserve, regions
    double peak_ev = 0.0;             // the view peak slider: 203 * 2^peak_ev nits
    bool anchor = true, carry_chroma = true;
    double anchor_knee = 0.9;         // Deliver: the anchor's knee on the SDR's max code (3.3); live on the viewer
    std::string container = "aces";   // "aces" or "linear"
    std::optional<double> wipe;       // off, or 0..1 across the plate
    bool flip_held = false;
    int region_sel = -1;
    std::string show = "model";       // Compare: "model" (RUDRA), "baseline", "sdr" (the plate, revision 6) or "sdr_graded" (the SDR as graded, 100 nits; 1.5)
    int view_layer = 0;               // Layer: 0 image, 1 false colour, 2 difference, 3 invented, 4 range
    // The viewer's own controls (docs/view.spec.md revision 6, 1 Nov 2026),
    // as Nuke's viewer: never in params(), never undone, never in a master.
    double view_ev = 0.0;             // f-stops, -10 to +10
    double view_gamma = 1.0;          // 0.2 to 5
    std::string wipe_left = "baseline", wipe_right = "model";   // the wipe's A | B
    bool clamp_zebra = false, clip_zebra = false;
    bool show_changes = false;        // Changes: tint what the model changed (view only, not in params())
    bool rail_left = true, rail_right = true, scopes_open = true;   // Window

    double display_nits() const;
    // JSON.stringify(params()), the settings a render and a master take.
    std::string params_json() const;
    // The composite the viewer draws with these settings.
    CompositeParams composite_params() const;
    // The source curve of the moment (3.1), the grade's; as a core enum.
    SourceCurve source_curve() const;

    std::size_t undo_depth() const { return undo_.size(); }
    std::size_t redo_depth() const { return redo_.size(); }

    // Called after every change, with what changed.
    enum Change : std::uint32_t { Grade = 1, Peak = 2, Wipe = 4, Delivery = 8, Flip = 16, Window = 32, View = 64 };
    void on_change(std::function<void(std::uint32_t)> cb) { changed_ = std::move(cb); }

    // ---- actions (engine/actions ids) --------------------------------------
    // Runs one of the session's actions (the modes, preserve, strength,
    // resets, undo, redo, containers, wipe); false for any other id.
    bool run(std::string_view action);
    static bool owns(std::string_view action);

    // ---- the page's handlers ----------------------------------------------
    void set_mode(std::string_view mode);        // setMode: no-op when unchanged
    void nudge_strength(double delta);           // nudgeStrength
    void strength_press();                       // the slider's pointerdown: pushUndo
    void strength_input(double value);           // its input event
    // The master exposure (13 Oct 2026): a slider as strength's (press pushes
    // the undo entry, input moves it), nudges of a third of a stop, a reset.
    void exposure_press();
    void exposure_input(double ev);
    void nudge_exposure(double delta);
    void reset_exposure();
    // The near-clip detail gain (9 Nov 2026): a slider press pushes the undo entry, input moves it.
    void highlight_detail_press();
    void highlight_detail_input(double gain);
    void peak_input(double peak_ev);             // the peak slider: not undone
    void toggle_preserve();                      // the Preserve check
    // The reconstruction region (spec rev 2): a slider press pushes the undo
    // entry and inputs move it, as strength's; the switch is one undo step.
    // Out-of-range values are clamped to reconstruction_region_error's limits.
    void region_press();
    void region_input(const ReconstructionRegion& r);
    void set_region_enabled(bool on);
    void reset_recon();
    void reset_regions();
    void undo();
    void redo();
    void set_container(std::string_view kind);
    void set_source(std::string_view id);          // the Source picker (3.1): no-op when unchanged or unknown id
    // 24 Nov 2026: the SDR holds the source's own codes, as the app reads every shot (stills, and a movie's frames
    // through PNG): BT.1886 then reads each code as the video code it is (CompositeParams::own_codes). The app sets
    // it; not part of the grade or undo.
    void set_own_codes(bool on);
    bool own_codes() const { return own_codes_; }
    // The Calibrate rows (3.2): slot 0..2; code -1 keeps the slot's code,
    // nits <= 0 empties the slot. No-op when nothing changes.
    void set_calibration(int slot, int code, double nits);
    void clear_calibration();
    // The usable anchors (nits > 0), what the composite takes.
    std::vector<CalibrationPoint> calibration_points() const;
    // The Reference block (3.4): a fit the app made from a loaded frame
    // (reference_fit.hpp fit_reference) replaces the anchors; Clear takes it
    // out. No-op when nothing changes.
    void set_reference(ReferenceFit fit);
    void clear_reference();
    // Painted masks (3.3). arm_mask picks the band being painted (-1 none; a
    // view change, not undone); the brush is a tool setting. A stroke:
    // stroke_begin (one undo step), then strokes in frame pixels of a
    // width x height frame (the set takes that size; a set of another size is
    // dropped first), then stroke_end. Invert and clear are steps of their own.
    void arm_mask(int band);
    int painted_band() const { return paint_band_; }
    void set_brush(const Brush& brush);
    const Brush& brush() const { return brush_; }
    void stroke_begin();
    void stroke(int width, int height, double x0, double y0, double x1, double y1, bool erase);
    void stroke_end();
    void invert_mask();
    void clear_mask(int band);
    void clear_masks();
    bool show_masks = true;   // the tint on the viewer while a band is armed
    bool show_region = true;  // RUDRA 1.1: the reconstruction region tinted on the viewer while it is on (view only)
    void toggle_wipe();                          // ACTIONS.wipe
    void set_wipe(double x);                     // a drag on the plate, clamped 0..1
    void set_show(std::string_view source);      // the Compare buttons: also ends a wipe
    void set_view_layer(int layer);              // the Layer buttons
    void toggle_changes();                       // the Changes button
    // Revision 6, the viewer toolbar. Each notifies View; none is undone.
    void set_view_ev(double ev);                 // clamped -10..10
    void nudge_view_ev(double delta);
    void toggle_view_ev();                       // Nuke's f/stop click: 0 <-> the last value that was not 0
    void set_view_gamma(double gamma);           // clamped 0.2..5
    void reset_viewer();                         // exposure 0, gamma 1
    void set_wipe_sources(std::string_view left, std::string_view right);   // "model", "baseline", "sdr" or "sdr_graded"; starts the wipe at 0.5 when off
    void flip_ab();                              // swaps the wipe's sides; without a wipe, A <-> B as the shown source
    void toggle_clamp_zebra();
    void toggle_clip_zebra();
    bool viewer_neutral() const { return view_ev == 0.0 && view_gamma == 1.0; }
    void toggle_anchor();                        // Deliver: anchor to the source exposure
    void set_anchor_knee(double knee);           // Deliver: the knee, 0.5 to 0.99; not undone (a delivery setting)
    void toggle_carry_chroma();                  // Deliver: carry the source chroma
    // The clip fill (12 Oct 2026), each an undo step: on or off; a peak in
    // nits for the clipped region at a normalised point (a click within 2% of
    // an earlier peak replaces it); every peak cleared.
    void toggle_clip_fill();
    void toggle_clean_skies();   // 1.5 Step 15, an undo step
    // 1.5 (5 Dec 2026): the Reflection panel. One undo step per call (a slider pushes on press, as Exposure: use
    // reflection_press() then reflection_input() while dragging). Invalid windows and values are clamped.
    void set_reflection(ReflectionState r);
    void reflection_press();
    void reflection_input(ReflectionState r);
    void set_clip_peak(double x, double y, double nits);
    void clear_clip_peaks();
    // A saved project's state (engine/project): the grade as one undo step,
    // then the view peak and the Deliver settings, as if set by hand.
    Result<void> load_state(const GradeSnapshot& g, double peak, bool anchor_on, bool carry, double knee,
                           std::string_view container_kind);

    // A Region EV value: press, move, release (the pointer's x in pixels),
    // and the double click that zeroes it.
    void region_press(int index, double x);
    void region_move(double x, bool shift);
    void region_release();
    void region_zero(int index);
    // A press on a row away from its value: selects it (drawRegions' .sel).
    void select_region(int index);

    // The window's keydown and keyup (KeyboardEvent.key). Returns the action
    // it ran, or the one the app must run ("open", "play", "prev" ... which
    // are not the session's), or empty. Modified keys do nothing.
    std::string key_down(std::string_view key, bool shift, bool modified = false, bool repeat = false);
    void key_up(std::string_view key);

private:
    bool own_codes_ = false;   // 24 Nov 2026: set_own_codes
    double last_view_ev_ = -2.0;   // toggle_view_ev's other value; -2 until one is set
    Result<void> accepts(HeadroomPolicy policy) const;
    SourceSupport source_support_;
    void push_undo();
    void restore(const GradeSnapshot& s);
    void notify(std::uint32_t what) const;

    std::vector<GradeSnapshot> undo_, redo_;
    int paint_band_ = -1;
    Brush brush_;
    bool in_stroke_ = false;
    std::function<void(std::uint32_t)> changed_;
    // The Region EV drag.
    int drag_ = -1;
    double drag_x0_ = 0.0, drag_ev0_ = 0.0;
    bool drag_moved_ = false;
};

}  // namespace rudra
