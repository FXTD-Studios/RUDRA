#pragma once
// The master (Phase 3 step 9, from the CLI of Phase 1 step 7): a frame to a
// master EXR and its sidecar, the stages of ui/server.py _render_master after
// the network -- composite and the master chain (core), measure (core), EXR
// and sidecar (deliver) -- and the Studio's render plan and publishing
// (master_targets and run_master). Decoding the still and running the network
// are the caller's (the CLI, the app's master job): deliver sees neither media
// nor infer, as the layer rule says.

#include <optional>
#include <filesystem>
#include <string>
#include <vector>
#include <memory>

#include "rudra/core/clean_skies.hpp"
#include "rudra/core/clip_fill.hpp"
#include "rudra/core/composite.hpp"
#include "rudra/core/dead_pixels.hpp"
#include "rudra/core/reference_fit.hpp"
#include "rudra/core/fields.hpp"
#include "rudra/core/image.hpp"
#include "rudra/core/master.hpp"
#include "rudra/core/reflection.hpp"
#include "rudra/platform/result.hpp"

namespace rudra {

struct MasterBand {
    std::string label;
    double low_nits = 0.0, high_nits = 0.0, ev = 0.0;
};

// The Studio's master parameters, with its defaults.
// 1.5 (5 Dec 2026): Reflection in the app, Batch, the movie export and the command line (core/reflection.hpp): inside a
// drawn window the master is split into Base (under the glass) + the reflection, and the reflection is dimmed. Automatic
// detection missed its gate (configs/experiments/step24_reflection_detector_1_5.json), so the window is the region, as
// the plug-in's Mask is. Off (or amount 1, no Glass, view picture): the master bit for bit.
struct ReflectionRequest {
    bool enabled = false;
    ReflectionWindow window;
    double amount = 1.0;            // 1: the master unchanged, 0: the reflection removed
    bool glass = false;             // the reflection follows Exposure like glass (falls faster below 0 EV)
    double glass_falloff = 2.0;     // stops of reflection per stop of exposure taken away
    std::string view = "picture";   // picture, base (under the glass), specular (the reflection alone)
    int source_bits = 8;            // the source's depth: how fine its codes can carry detail under the reflection
    std::uint32_t seed = 0;         // the grain's seed (the frame number); runtime, not in the JSON
    // 1.5 (10 Dec 2026): keys (core ReflectionKey): the window and amount move through the shot; empty, the one window
    // and amount above. In the JSON ("keys"). `frame` is the shot's frame this request grades (runtime, as seed is): set
    // where seed is set (the viewer, MasterJob, the movie export).
    std::vector<ReflectionKey> keys;
    int frame = 0;
    bool protect_shadows = false;
    bool full_removal = false;
    bool fill_mask = false;   // request a separate map for an explicit AI Fill job
    bool operator==(const ReflectionRequest&) const = default;
};
// The request at its frame: the keys' window and amount in place of the one window and amount (as is with no keys).
ReflectionRequest reflection_at_frame(const ReflectionRequest& r);
// Whether it changes anything at this Exposure (a window drawn and the controls off their neutral values). Glass acts
// only below 0 EV (1.5 row 59: at 0 EV or above and Reflection at 100 % the split ran and changed nothing).
bool reflection_acts(const ReflectionRequest& r, double exposure_ev = 0.0) noexcept;

struct MasterRequest {
    std::string checkpoint;                 // recorded, not loaded: the package is the model
    // The source's straight alpha in [0, 1] (1 Nov 2026), from an RGBA still or an
    // alpha movie's frame; empty for none. Written as EXR A with RGB premultiplied
    // (deliver/exr.hpp), in either container. The reconstruction never sees it.
    std::optional<PlanarBuffer> alpha;
    // The analytic reconstruction: no model ran (the fields were
    // analytic_fields()). Recorded in the EXR (rudra:reconstruction) and the
    // sidecar ("reconstruction"); left out of both when a model ran, so
    // masters made with one read as they did before.
    bool analytic = false;
    bool preserve_outside = true;
    std::string recovery_mode = "all";      // all, highlights, shadows, off
    double strength = 1.0;
    // Spec revision 2 (RUDRA 1.1, 5 Nov 2026): where the reconstruction may act
    // (core/composite.hpp). In the JSON (`reconstruction_region`), the EXR
    // (rudra:reconstructionRegion) and the sidecar only when on, so every
    // master before reads the same.
    ReconstructionRegion region;
    // RUDRA 1.1 priority 3 (5 Nov 2026): write <name>.mattes.exr beside the master: float32
    // channels rudra.highlight, rudra.shadow, rudra.changed, rudra.region (with a region) and
    // rudra.paint.<band> (painted masks), core reconstruction_mattes. In the JSON, EXR and
    // sidecar only when on.
    bool mattes = false;
    // RUDRA 1.1: where the mattes (and the regions picture) go instead of beside the master,
    // as <master stem>.mattes.exr: a movie export's frames folder holds frames only. Empty:
    // beside the master. Not in the JSON (the app sets it for the movie it is making).
    std::filesystem::path mattes_dir;
    // RUDRA 1.1 priority 4 (5 Nov 2026): <name>.ev-2.png, .ev+0.png, .ev+2.png beside the master,
    // rendered from the EXR as written (read back), and the preview-to-export check: the same
    // brackets from the in-memory picture the viewer shows, compared code for code. In the JSON,
    // EXR and sidecar only when on.
    bool brackets = false;
    // 1.3 (23 Nov 2026): Deliver's Output size (core/resample.hpp): "source", "2x", "uhd" or
    // "hd". The master, its alpha, mattes and brackets are written at it; the sidecar's
    // resolution is the file's, with output_size naming the source's. In the JSON only when
    // not "source", so every master before reads the same.
    std::string output_size = "source";
    std::vector<MasterBand> regions;        // empty: the neutral default bands
    double region_softness_stops = 1.0;
    bool anchor = true;
    double anchor_knee = 0.9;
    bool carry_chroma = true;
    // Read chroma before shoulder expansion while keeping the shoulder's luminance.
    bool shoulder_sdr_chroma = false;
    double chroma_knee = 0.99;
    bool settle_grain = true;               // at anchor_knee
    std::string source_space = "rec709";
    std::string container = "aces";         // aces (ACES 2065-1), acescg, linear (Rec.2020) or rec709 (linear; RUDRA 1.1)
    bool exr_half = true;                  // false: 32-bit float grading master
    // 1.2.6 (readiness report, checklist item 8): lossless ZIP for the ACEScg and linear
    // containers. The ACES 2065-1 file stays the uncompressed ST 2065-4 container.
    bool exr_zip = false;
    // 1.3 (24 Nov 2026): Deliver's EXR compression: 16 scanlines a block (ZIP) or 1 (ZIPS); in the
    // JSON only when 1, so every request before reads the same.
    int exr_zip_lines = 16;
    // 1.3.2 (28 Nov 2026): any other OpenEXR compression ("rle", "piz", "pxr24", "b44", "b44a", "dwaa", "dwab";
    // deliver/exr.hpp exr_compression_id), for every container, ACES 2065-1 included. Empty: exr_zip and exr_zip_lines
    // decide, as before; in the JSON only when set, so every request before reads the same.
    std::string exr_compression;
    // Roadmap 3.1: the curve that made the SDR (core/source_curve.hpp ids).
    // "unknown" is the ACES inverse, and is left out of the JSON and the
    // sidecar so every master before 3.1 reads the same.
    std::string source_curve = "unknown";
    // 24 Nov 2026: the SDR holds the source's own codes (a still, or a movie frame as the app reads it): BT.1886 and
    // BT.1886 shadows read each code as the BT.709 video code it is (core/composite.hpp CompositeParams::own_codes).
    // render_master and render_analytic_master set it for the still they decode, the app for every shot;
    // "own_codes" in the JSON.
    bool own_codes = false;
    // 1.5 rows 21b and 21c (core composite.hpp shoulder_hue_keep): on the BT.1886 shoulder, bright colours keep the SDR's
    // hue at the shoulder's brightness. On by default from 7 Dec 2026; "shoulder_hue_keep": false in the JSON gives the
    // gate's "before". Not set by the app.
    bool shoulder_hue_keep = true;
    // Roadmap 3.2: the anchors over it; empty for none, left out of the JSON
    // and the sidecar then.
    std::vector<CalibrationPoint> calibration;
    // Roadmap 3.4: the reference match (core/reference_fit.hpp); empty for
    // none, left out of the JSON and the sidecar then. Replaces the anchors.
    ReferenceFit reference;
    // Roadmap 3.3: the painted masks (core/masks.hpp). In the JSON as
    // `masks_file`, a PNG path read on parse; written beside the master as
    // <name>.masks.png and named in the sidecar. Null for none.
    std::shared_ptr<const MaskSet> masks;
    std::string masks_file;   // where the JSON pointed, or where write_master wrote them
    // 12 Oct 2026: the clip fill (core/clip_fill.hpp) in the analytic
    // reconstruction, and the peaks set on clipped regions. On by default;
    // in the JSON only when off or with peaks. With a model it does nothing:
    // the model's own residual is what fills there.
    bool clip_fill = true;
    // Limit only the automatic dome on large clipped regions. Explicit peaks still win.
    double clip_fill_large_max_ev = ClipFillOptions{}.large_max_ev;
    std::vector<ClipOverride> clip_peaks;
    // 9 Nov 2026: the clip fill's near-clip detail gain (ClipFillOptions::detail_gain),
    // 1 = off; in the JSON and the sidecar only when not 1.
    double highlight_detail = 1.0;
    // 18 Nov 2026 (1.2.6): the source was written by a lossy codec (a JPEG):
    // the clip fill smooths its compression noise near white and keeps the
    // flame's hue (lossy_source_clip_options). In the JSON only when true.
    bool lossy_source = false;
    // 1.5 (3 Dec 2026), acceptance only: the clip fill handed over as a residual, as before (ClipFillOptions::
    // legacy_residual), for configs/experiments/clipfill_composite_gain_1_5.json's "before". Not set by the app.
    bool clip_fill_legacy_residual = false;
    // The shared lift on partly clipped near-whites (row 24): 7 Dec 2026 on by default, after its second registration
    // passed (configs/experiments/row24b_partial_lift_soft_1_5.json). false gives the gates' "before". Not set by the app.
    bool clip_fill_partial_lift_shared = true;
    // 6 Dec 2026 (row 24b): with the shared lift, how many stops of reordering bring it in fully (0: 5 Dec's all or nothing).
    double clip_fill_partial_lift_soft_stops = 0.05;
    // 1.5 (3 Dec 2026), Step 15 clean skies (core/clean_skies.hpp): the analytic route on an 8-bit source debands the
    // SDR before the Source curve (a lossy 8-bit movie also gets the light temporal denoise), and its 10-bit movie
    // master is dithered. On by default; in the JSON only when off ("clean_skies": false).
    bool clean_skies = true;
    // Fade the 8-bit cleanup in from source black to the first nonzero code.
    bool protect_black = false;
    // Preserve coherent fine lines during the spatial part of 8-bit cleanup.
    bool protect_texture = false;
    // 5 Dec 2026: the shot's dead pixel fix (core/dead_pixels.hpp): the spots the user fixed, in the pixels of a frame of
    // dead_pixels_width x dead_pixels_height. Every path that decodes the source takes them out first
    // (apply_dead_pixel_fix): the app's masters, the movie export (HDR10, HLG, ProRes), Batch and the command line.
    // Before, only the app's viewer and its EXR masters did, so a movie export brought them back. In the JSON only when
    // there are spots ("dead_pixels": {"width", "height", "spots"}), so every request before reads the same.
    std::vector<DeadPixel> dead_pixels;
    int dead_pixels_width = 0, dead_pixels_height = 0;
    // 13 Oct 2026: the master exposure in stops, with the grade (after the
    // anchor, before the Region EV bands). In the JSON and the sidecar only
    // when not 0, so every master before reads the same.
    double exposure_ev = 0.0;
    // 1.5 (5 Dec 2026): Reflection inside a drawn window (above). In the JSON ("reflection") only when enabled.
    ReflectionRequest reflection;
    // Owned by one sequential render. Do not share across jobs or serialize.
    std::shared_ptr<ReflectionHistory> reflection_history;
    // 16 Oct 2026, provenance (roadmap 1.3): what made the master, for the
    // record. Runtime facts, never in the request JSON. The source file is
    // hashed (rudra:sourceSha256) when set; the checkpoint's SHA-256 is the
    // package manifest's source_sha256, empty for the analytic
    // reconstruction; tiled says whether the network ran in tiles.
    std::string checkpoint_sha256;
    std::filesystem::path source_file;
    bool tiled = false;
};

// The fill's options for this request (the defaults, with its peaks).
ClipFillOptions clip_fill_options(const MasterRequest& q);

// The fields of the analytic reconstruction for this request: the clip fill's
// when it is on (clip_fill_fields at kAnalyticConstants), analytic_fields when
// it is off. What every analytic path (master, movie, the app's view) uses.
Fields analytic_fields_for(const SdrImage& sdr, const MasterRequest& q, ClipFill* detail = nullptr);

// Step 15 (1.5): whether clean skies runs for this request on a source of `source_bits` per channel (the analytic
// route, clean_skies on, an 8-bit source), and the SDR it then works from: debanded, and on a lossy movie denoised
// over time by `temporal` (the caller's, reset at each cut). Not applying: the frame as it is. Every analytic path
// (master, movie, OFX) takes the frame from here before analytic_fields_for, so the fill, the curve, the anchor and
// the colour carry all read the same cleaned picture.
// 5 Dec 2026: the request's dead pixel fix on a decoded frame (any size: fix_dead_pixels scales the spots). Nothing to
// fix: the frame is left as it is.
void apply_dead_pixel_fix(PlanarBuffer& rgb, const MasterRequest& q);
bool clean_skies_applies(const MasterRequest& q, int source_bits);
SdrImage clean_skies_frame(const SdrImage& sdr, const MasterRequest& q, int source_bits, TemporalClean* temporal = nullptr);

struct MasterResult {
    int maxcll = 0, maxfall = 0;
    double peak_nits = 0.0;
    int width = 0, height = 0, source_bits = 0;
    std::filesystem::path exr, sidecar;
    std::filesystem::path masks, mattes;   // beside the master when written (painted masks; RUDRA 1.1 mattes)
    std::filesystem::path reflection_mask;
    std::filesystem::path regions;         // RUDRA 1.1: <name>.regions.png, the pixel classes, with the mattes
    std::vector<std::filesystem::path> brackets;   // RUDRA 1.1: -2, 0, +2 EV PNGs
    int bracket_max_code_delta = -1;               // preview vs export, worst 8-bit code over the brackets; -1 none
};

// The request as the Studio's params dict (what the golden index records).
Result<MasterRequest> master_request_from_json(const std::string& json_text);
// And back: what `rudra-native master --params` reads for the same master.
std::string master_request_json(const MasterRequest& q);

// The reconstruction region (spec revision 2) as the JSON object masters,
// projects and sidecars write, and back (enabled on read; checked).
std::string reconstruction_region_json(const ReconstructionRegion& r);
Result<ReconstructionRegion> reconstruction_region_from_json(const std::string& json_text);

// The master's picture before any file: the request's composite (mode,
// strength, preserve, source curve, calibration or reference, masks), then
// the anchor, chroma and grain stages and the grade, in absolute nits in the
// frame's own primaries. write_master writes it; the graded movie export
// (video/convert) encodes it.
struct GradedMaster {
    CompositeParams params;
    NetworkLinearImage network;   // the composite, before the stages
    NitsFrame nits;               // what is delivered
    bool graded = false;          // Region EV moved something
    std::vector<float> reflection_holes;
};
// `settle_hold`: the anchor's hold through it (core/master.hpp anchor_to_sdr).
Result<GradedMaster> grade_master(const SdrImage& sdr, const Fields& fields, const FrameScalars& scalars,
                                  const ModelConstants& model, const MasterRequest& request,
                                  const HoldSettle& settle_hold = {});

// One frame, decoded (`source_bits` its depth) and through the network
// (fields, scalars), to `out` and its .json beside it.
Result<MasterResult> write_master(const SdrImage& sdr, int source_bits, const Fields& fields,
                                  const FrameScalars& scalars, const ModelConstants& model,
                                  const MasterRequest& request, const std::filesystem::path& out);

// ---- the render plan (master_targets) -------------------------------------

struct RenderPlan {
    std::string render_dir;           // an absolute folder
    std::string render_name = "master";
    int render_count = 1;
    int frame_start = 1;
    bool sequence = false;            // render_mode "sequence": name.000001.exr ...; else name.exr
    int padding = 6;                  // 1.5 final: the frame number's digits (Batch writes name.1001.exr: 4)
};
// The files a render will write, in order; refused (with the Studio's
// message) for a relative folder, a bad name or range, or any file or
// sidecar that exists already.
Result<std::vector<std::filesystem::path>> master_targets(const RenderPlan& plan);

// run_master's publishing: write into a staging folder beside `out`, then
// link the EXR and its sidecar into place without replacing anything.
Result<MasterResult> publish_master(const SdrImage& sdr, int source_bits, const Fields& fields,
                                    const FrameScalars& scalars, const ModelConstants& model,
                                    const MasterRequest& request, const std::filesystem::path& out);

}  // namespace rudra
