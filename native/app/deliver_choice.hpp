#pragma once
// The Deliver tab's choices (27 Oct 2026): what renders the files, which
// frames, the file type, its colour and, for a movie, its bit depth.
//
//   source    "aces": the learned ACES 2.0 model kept loaded (aces_engine.hpp),
//             what the viewer shows when it is ready; "analytic": the analytic
//             reconstruction (Master EXR and the movie exports, as before).
//   output    "still" (the frame on screen), "sequence" (every loaded frame,
//             one file each) or "movie" (one MOV).
//   image     a still or a sequence: "exr32", "exr16" "dpx10", "dpx12", "dpx16" or "tiff16".
//   gamut     an EXR: "ap0" (ACES 2065-1) or "acescg" (AP1); the analytic
//             source's other choice is "linear" (Rec.2020 scene linear).
//   encoding  a DPX or a movie: "logc4", "acescct", "pq" (at pq_peak), "hlg" or "sdr"
//             (the learned source's HLG is ACES 2.0 HDR 1000 on Rec.2100-HLG, its SDR
//             the SDR 100 Rec.709 trim pass; 28 Oct 2026 review) (the learned
//             source's PQ is the ACES 2.0 HDR 1000-nit output transform; the
//             analytic source's is its graded PQ, to the peak and knee).
//   bits      a movie: 10 (ProRes 422 HQ or 4444) or 16 (uncompressed RGB, 'b48r').
//   ai_fill   the learned source's EXR still, sequence or movie (6 Nov 2026), the analytic
//             ACES 2065-1 EXR: also an AI-filled copy
//             (genfill_job.hpp, layer 3), with its thresholds, prompts, seed and steps.
//
// Pure functions, so the tests check every combination without a window.

#include <QJsonObject>
#include <QString>

#include <utility>
#include <vector>

#include "genfill_job.hpp"

namespace rudra::app {

struct DeliverChoice {
    QString source = "aces";
    QString output = "still";
    QString image = "exr32";
    QString gamut = "ap0";
    QString encoding = "logc4";
    int bits = 10;
    int pq_peak = 1000;              // the learned PQ target: 1000, 2000 or 4000 nits (ACES 2.0, P3 D65)
    QString codec = "prores422hq";   // 10-bit: "prores422hq", "prores4444", "prores4444xq" (learned) or "hevc10" (learned, PQ: HDR10 MP4)
    bool keep_exr = false;           // learned movie: the EXR masters beside it
    bool mattes = false;             // analytic EXR still / sequence: <name>.mattes.exr beside each (RUDRA 1.1)
    bool brackets = false;           // analytic EXR still / sequence: -2 / 0 / +2 EV PNGs beside each (RUDRA 1.1)
    double fps = 24.0;               // a movie made from stills
    bool ai_fill = false;            // learned EXR still / sequence: then the AI fill of the master
    GenFillOptions ai;               // its thresholds, prompts, seed and steps
    // 1.3 (23 Nov 2026): Output size, core/resample.hpp: "source", "2x", "uhd" (3840 wide) or
    // "hd" (1920 wide). A clean resize of the master (no ringing, nothing invented); the source's
    // own size while the AI fill is on, and for the analytic movie of a movie (the export queue).
    QString size = "source";
    // 1.3 (24 Nov 2026): EXR compression: "zip" (16 scanlines a block, the default since 1.2.6), "zips"
    // (1 scanline) or "none"; 1.3.2 (28 Nov 2026): every OpenEXR compression the build writes (deliver/exr.hpp:
    // "rle", "piz", "pxr24", "b44", "b44a", "dwaa", "dwab"), on both routes and for ACES 2065-1 too, which is then
    // no longer the SMPTE ST 2065-4 container (uncompressed) and says so in its header.
    QString exr_compression = "zip";
    bool dpx() const { return image == "dpx10" || image == "dpx12" || image == "dpx16"; }
    bool encoded_image() const { return dpx() || image == "tiff16"; }
    bool supports_movie12() const { return codec == "prores4444xq" || dnx(); }
    bool dnx() const { return codec == "dnxhr_hqx" || codec == "dnxhr_444"; }
    QString image_label() const {
        return dpx() ? QStringLiteral("DPX %1-bit").arg(image.right(2)) : QStringLiteral("TIFF 16-bit");
    }
    bool operator==(const DeliverChoice&) const = default;
};

// What the analytic source can write, for a shot that is a movie, a folder of
// frames or a still: the choice moved to the nearest one it can (EXR 32-bit,
// a 16-bit movie in PQ, a folder's movie in PQ). The learned source takes all.
bool movie12_available();
DeliverChoice deliver_fit(DeliverChoice c, bool aces_source, bool shot_movie, bool shot_folder);

// 1.5 Step 18 (2 Dec 2026): Deliver presets per screen (configs/experiments/step18_show_at_best_1_5.json). A preset
// only sets the tab's own choices; deliver_fit then moves what the route and the shot cannot write to the nearest
// they can (the analytic route writes PQ for HLG, and a 32-bit EXR).
//   hdr_tv_1000    HDR TV at 1,000 nits (HDR10): movie (still for a still), PQ at 1,000 nits, 10-bit, HEVC HDR10
//                  (the learned route; ProRes 422 HQ on the analytic one)
//   phone_web_hlg  iPhone and YouTube (HLG): movie (still for a still), HLG, 10-bit, ProRes 422 HQ
//   aces_master    the ACES master for the colourist: sequence (still for a still), OpenEXR half, ACES 2065-1, no
//                  compression (SMPTE ST 2065-4)
struct DeliverPreset {
    QString id, label, tip;
};
const std::vector<DeliverPreset>& deliver_presets();
// The set_deliver() keys and values a preset sets, in order ({} for an id that is not a preset).
std::vector<std::pair<QString, QString>> deliver_preset_fields(const QString& id, bool shot_movie, bool shot_folder);
// The choice with a preset's fields set, then deliver_fit: what the tab writes. An unknown id: deliver_fit alone.
DeliverChoice deliver_with_preset(DeliverChoice c, const QString& id, bool aces_source, bool shot_movie, bool shot_folder);
// The first preset the choice already is (setting it changes nothing after deliver_fit), or "custom".
QString deliver_preset_of(const DeliverChoice& c, bool aces_source, bool shot_movie, bool shot_folder);

// Whether this choice can have the AI fill: the learned source's EXR (still or sequence) or
// movie (6 Nov 2026), or the analytic EXR in ACES 2065-1.
bool ai_fill_possible(const DeliverChoice& c, bool aces_source);

// The learned engine's master request fields (cli/aces_v2_deliver.hpp):
// exr, exr_gamut, log, log_formats. Frames, fps, name and start are the window's.
QJsonObject aces_deliver_fields(const DeliverChoice& c);
// The file fields alone (what aces_deliver_fields adds the Output size to).
QJsonObject aces_deliver_format_fields(const DeliverChoice& c);
// 1.3.2: an EXR compression id into a request: none, ZIP and ZIPS as 1.3 wrote them (exr_zip, exr_zip_lines), every
// other one as exr_compression (cli/aces_v2_deliver.hpp, deliver/master.hpp).
void put_exr_compression(QJsonObject& o, const QString& id);

// The trims as the engine takes them ({} when they change nothing).
QJsonObject aces_trims_fields(double strength, double saturation, double peak_nits, double exposure_ev = 0.0,
                              double contrast = 1.0);

// The analytic movie's export format (the queue's and `rudra-native deliver`'s):
// prores422hq / prores4444, with _acescct or _logc4 for a log, or rgb16mov.
QString analytic_movie_format(const DeliverChoice& c);

// The Signal card: container, transfer, primaries.
struct DeliverSignal {
    QString container, transfer, primaries;
};
DeliverSignal deliver_signal(const DeliverChoice& c, bool aces_source);
// "PQ", "PQ 4000", "HLG", "SDR Rec.709", "LogC4", "ACEScct".
QString deliver_encoding_words(const DeliverChoice& c);

// The pipe's last step ("learned ACES 2.0 → ACES 2065-1 EXR, float32"); empty
// for the analytic EXR, whose words the pipe already has.
QString deliver_pipe_label(const DeliverChoice& c, bool aces_source);

// The Render card's file path, as Nuke's Write takes it (29 Oct 2026):
// "D:/Renders/SH010/SH010_hdr.####.exr" (also %04d), "…/SH010_hdr.mov".
struct RenderPath {
    QString dir, name, ext;
    int padding = 0;             // the #'s; 0 = no frame number (a movie)
    QString separator = ".";     // between the name and the number: ".", "_" or ""
    bool operator==(const RenderPath&) const = default;
};
RenderPath parse_render_path(const QString& path);
QString compose_render_path(const RenderPath& p);   // native separators
// The file type of this choice: "exr", "dpx" or "mov".
QString render_ext(const DeliverChoice& c);

// The Render button's words ("Master EXR" for the analytic EXR, as before).
QString deliver_button_text(const DeliverChoice& c, bool aces_source);

}  // namespace rudra::app
