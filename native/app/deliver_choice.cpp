#include "deliver_choice.hpp"

#include <QDir>
#include <QRegularExpression>
#include <QSettings>

#include <algorithm>
#include <cmath>

#include "rudra/deliver/exr.hpp"
#include "rudra/platform/process.hpp"

namespace rudra::app {

bool movie12_available() {
    return bool(rudra::find_executable("rudra-12"));
}

DeliverChoice deliver_fit(DeliverChoice c, bool aces_source, bool shot_movie, bool shot_folder) {
    if (c.output != "still" && c.output != "sequence" && c.output != "movie") c.output = "still";
    if (c.image != "exr32" && c.image != "exr16" && !c.encoded_image()) c.image = "exr32";
    if (c.encoding != "logc4" && c.encoding != "acescct" && c.encoding != "pq" && c.encoding != "hlg" && c.encoding != "sdr")
        c.encoding = "logc4";
    if (c.pq_peak != 1000 && c.pq_peak != 2000 && c.pq_peak != 4000) c.pq_peak = 1000;
    // A movie is made from a movie or a folder of frames, not from one still.
    if (c.output == "movie" && !shot_movie && !shot_folder) c.output = "still";
    // The SDR pass and the 2000 / 4000-nit targets are the learned engine's; the analytic PQ is graded on its tab.
    // 1.5 (3 Dec 2026): HLG on the analytic route too, for a movie made from a movie: the export queue's "hlg"
    // (HEVC 10-bit, BT.2100 HLG, as the Export sheet writes it). A still or a folder's movie stays PQ.
    const bool analytic_hlg = !aces_source && c.encoding == "hlg" && c.output == "movie" && shot_movie;
    if (!aces_source && (c.encoding == "sdr" || (c.encoding == "hlg" && !analytic_hlg))) c.encoding = "pq";
    if (!aces_source) c.pq_peak = 1000;
    if (c.bits != 10 && c.bits != 16 && !(aces_source && c.bits == 12 && c.supports_movie12())) c.bits = 10;
    if (c.codec != "prores422hq" && c.codec != "prores4444" && c.codec != "prores4444xq" && c.codec != "hevc10" && !c.dnx())
        c.codec = "prores422hq";
    // ProRes 4444 XQ and HDR10 HEVC are the learned engine's (28 Oct 2026); HEVC is PQ, 10-bit.
    if (!aces_source && c.codec == "prores4444xq") c.codec = "prores4444";
    if (!aces_source && (c.codec == "hevc10" || c.dnx())) c.codec = "prores422hq";
    if (analytic_hlg) {   // the export queue's HLG is HEVC 10-bit
        c.codec = "hevc10";
        c.bits = 10;
    } else if (c.codec == "hevc10") {   // HDR10 is PQ (at its peak), 10-bit
        if (c.encoding != "pq") c.encoding = "pq";
        c.bits = 10;
    }
    if (!(c.fps > 0.0 && c.fps <= 240.0)) c.fps = 24.0;
    if (c.size != "source" && c.size != "2x" && c.size != "uhd" && c.size != "hd") c.size = "source";
    // 1.3.2: any OpenEXR compression this build writes; anything else (or one this build lacks) is ZIP again.
    if (const auto ec = rudra::parse_exr_compression(c.exr_compression.toStdString()); !ec || !rudra::exr_compression_available(*ec))
        c.exr_compression = "zip";
    c.ai.tau_high = std::clamp(c.ai.tau_high, 128, 256);
    c.ai.tau_low = std::clamp(c.ai.tau_low, -1, 64);
    if (c.ai.tau_low >= c.ai.tau_high) c.ai.tau_low = -1;
    c.ai.steps = std::clamp(c.ai.steps, 1, 100);
    c.ai.seed = std::max(c.ai.seed, 0);
    c.ai.brightness = std::clamp(c.ai.brightness, -3.0, 3.0);
    c.ai.prompt_strength = std::isfinite(c.ai.prompt_strength) ? std::clamp(c.ai.prompt_strength, 0.0, 2.0) : 1.0;   // RUDRA 1.1
    c.ai.shape_gain = std::isfinite(c.ai.shape_gain) ? std::clamp(c.ai.shape_gain, 0.0, 2.0) : 1.0;
    if (!ai_fill_possible(c, aces_source)) c.ai_fill = false;
    if (aces_source) {
        if (c.gamut != "ap0" && c.gamut != "acescg") c.gamut = c.gamut == "linear" ? "acescg" : "ap0";
        // ACES 2065-1 is the SMPTE ST 2065-4 container: half float RGB (28 Oct 2026 review).
        if (c.gamut == "ap0" && c.image == "exr32") c.image = "exr16";
        return c;
    }
    // The analytic master is a 32-bit EXR in ACES 2065-1 or linear Rec.2020.
    c.image = "exr32";
    if (c.gamut != "ap0" && c.gamut != "linear" && c.gamut != "acescg" && c.gamut != "rec709") c.gamut = "ap0";   // RUDRA 1.1: four
    c.keep_exr = false;
    // Its 16-bit movie and a folder's movie are the graded PQ only.
    if (c.output == "movie" && (c.bits == 16 || !shot_movie)) c.encoding = "pq";
    return c;
}

const std::vector<DeliverPreset>& deliver_presets() {
    static const std::vector<DeliverPreset> p{
        {"hdr_tv_1000", "HDR TV · 1,000 nits (HDR10)",
         "A movie in PQ at a 1,000-nit peak, 10-bit: HEVC HDR10 with MaxCLL / MaxFALL in the file on the learned route, "
         "ProRes 422 HQ in PQ on the analytic one"},
        {"phone_web_hlg", "iPhone and YouTube (HLG)",
         "A movie in HLG (BT.2100, 1,000-nit system gamma), 10-bit: what phones and YouTube play as HDR. ProRes 422 HQ "
         "on the learned route; HEVC (MP4) on the analytic one. A still or a folder's movie on the analytic route is PQ"},
        {"aces_master", "ACES master for the colourist",
         "An OpenEXR sequence in ACES 2065-1 (AP0), half float, uncompressed: the SMPTE ST 2065-4 container a grading "
         "suite takes (the analytic route writes 32-bit float)"},
    };
    return p;
}

std::vector<std::pair<QString, QString>> deliver_preset_fields(const QString& id, bool shot_movie, bool shot_folder) {
    const bool moving = shot_movie || shot_folder;
    if (id == "hdr_tv_1000")
        return {{"output", moving ? "movie" : "still"}, {"image", "dpx10"}, {"encoding", "pq"}, {"pq_peak", "1000"},
                {"bits", "10"}, {"codec", "hevc10"}};
    if (id == "phone_web_hlg")
        return {{"output", moving ? "movie" : "still"}, {"image", "dpx10"}, {"encoding", "hlg"}, {"bits", "10"},
                {"codec", "prores422hq"}};
    if (id == "aces_master")
        return {{"output", moving ? "sequence" : "still"}, {"image", "exr16"}, {"gamut", "ap0"}, {"exr_compression", "none"}};
    return {};
}

DeliverChoice deliver_with_preset(DeliverChoice c, const QString& id, bool aces_source, bool shot_movie, bool shot_folder) {
    for (const auto& [k, v] : deliver_preset_fields(id, shot_movie, shot_folder)) {
        if (k == "output") c.output = v;
        else if (k == "image") c.image = v;
        else if (k == "encoding") c.encoding = v;
        else if (k == "pq_peak") c.pq_peak = v.toInt();
        else if (k == "bits") c.bits = v.toInt();
        else if (k == "codec") c.codec = v;
        else if (k == "gamut") c.gamut = v;
        else if (k == "exr_compression") c.exr_compression = v;
    }
    return deliver_fit(c, aces_source, shot_movie, shot_folder);
}

QString deliver_preset_of(const DeliverChoice& c, bool aces_source, bool shot_movie, bool shot_folder) {
    const DeliverChoice now = deliver_fit(c, aces_source, shot_movie, shot_folder);
    for (const DeliverPreset& p : deliver_presets())
        if (deliver_with_preset(now, p.id, aces_source, shot_movie, shot_folder) == now) return p.id;
    return QStringLiteral("custom");
}

bool ai_fill_possible(const DeliverChoice& c, bool aces_source) {
    // RUDRA 1.1 (5 Nov 2026): the analytic EXR master too, in ACES 2065-1 (the fill reads AP0 and AP1
    // only), so the luminance region, the mattes and the prompts work on one render.
    // 6 Nov 2026: the learned movie too: its masters are rendered as EXR, filled, then the movie is
    // made from the filled frames (aces-v2-serve "encode"). The analytic movie has no such path yet.
    if (c.output == "movie") return aces_source;
    return (aces_source || c.gamut == "ap0") && (c.image == "exr32" || c.image == "exr16");
}

QJsonObject aces_deliver_fields(const DeliverChoice& c) {
    QJsonObject o = aces_deliver_format_fields(c);
    if (c.size != "source") o["output_size"] = c.size;   // 1.3: Output size
    return o;
}

QJsonObject aces_deliver_format_fields(const DeliverChoice& c) {
    const QString log = c.encoding == "pq"    ? QStringLiteral("pq%1").arg(c.pq_peak)
                        : c.encoding == "hlg" ? QStringLiteral("hlg1000")
                        : c.encoding == "sdr" ? QStringLiteral("sdr709")
                                              : c.encoding;
    if (c.output == "movie") {
        const QString fmt = c.bits == 16 ? QStringLiteral("mov16") : c.bits == 12 ? c.codec + "_12" : c.codec;
        QJsonObject o{{"exr", !c.keep_exr ? "none" : c.gamut == "ap0" ? "half" : "float"}, {"exr_gamut", c.gamut}, {"log", log},
                      {"log_formats", fmt}};
        if (c.keep_exr) put_exr_compression(o, c.exr_compression);   // 1.3.2: the kept EXR masters too
        return o;
    }
    if (c.encoded_image()) return {{"exr", "none"}, {"log", log}, {"log_formats", c.image}};
    // 1.2.6 (readiness report, checklist item 8): the ACEScg master lossless ZIP; 1.3 (24 Nov 2026): Deliver's EXR
    // compression; 1.3.2 (28 Nov 2026): every OpenEXR compression, ACES 2065-1 included.
    QJsonObject o{{"exr", c.image == "exr16" ? "half" : "float"}, {"exr_gamut", c.gamut}};
    put_exr_compression(o, c.exr_compression);
    return o;
}

void put_exr_compression(QJsonObject& o, const QString& id) {
    const rudra::ExrCompression c = rudra::parse_exr_compression(id.toStdString()).value_or(rudra::ExrCompression::Zip);
    o.remove("exr_compression");
    o.remove("exr_zip_lines");
    if (c == rudra::ExrCompression::None || c == rudra::ExrCompression::Zip || c == rudra::ExrCompression::Zips) {
        o["exr_zip"] = c != rudra::ExrCompression::None;
        if (c == rudra::ExrCompression::Zips) o["exr_zip_lines"] = 1;
    } else {
        o["exr_zip"] = false;
        o["exr_compression"] = QString::fromLatin1(rudra::exr_compression_id(c));
    }
}

QJsonObject aces_trims_fields(double strength, double saturation, double peak_nits, double exposure_ev, double contrast) {
    if (strength == 1.0 && saturation == 1.0 && peak_nits <= 0 && exposure_ev == 0.0 && contrast == 1.0) return {};
    QJsonObject o{{"strength", strength}, {"saturation", saturation}, {"peak_nits", peak_nits}};
    if (exposure_ev != 0.0) o["exposure_ev"] = exposure_ev;
    if (contrast != 1.0) o["contrast"] = contrast;
    return o;
}

QString analytic_movie_format(const DeliverChoice& c) {
    if (c.encoding == "hlg") return QStringLiteral("hlg");   // 1.5: the export queue's HLG (HEVC 10-bit)
    if (c.bits == 16) return QStringLiteral("rgb16mov");
    const QString base = c.codec == "prores4444" ? QStringLiteral("prores4444") : QStringLiteral("prores422hq");
    return c.encoding == "pq" ? base : base + "_" + c.encoding;
}

namespace {
QString encoding_transfer(const QString& e, bool aces_source, int pq_peak = 1000) {
    if (e == "logc4") return QStringLiteral("ARRI LogC4 (scene-referred)");
    if (e == "acescct") return QStringLiteral("ACEScct (scene-referred)");
    if (e == "hlg") return aces_source ? QStringLiteral("HLG — ACES 2.0 HDR 1000 nits")
                                       : QStringLiteral("HLG — BT.2100, 1,000-nit reference display");
    if (e == "sdr") return QStringLiteral("BT.1886 — ACES 2.0 SDR 100 nits (trim pass)");
    return aces_source ? QStringLiteral("PQ — ACES 2.0 HDR %1 nits").arg(pq_peak) : QStringLiteral("PQ — graded to the peak and knee");
}
QString encoding_primaries(const QString& e, bool aces_source) {
    if (e == "logc4") return QStringLiteral("ARRI Wide Gamut 4");
    if (e == "acescct") return QStringLiteral("AP1 (ACEScct)");
    if (e == "sdr") return QStringLiteral("Rec.709");
    // The ACES 2.0 HDR 1000 output is mastered to P3 D65 inside the Rec.2020 container.
    return aces_source ? QStringLiteral("Rec.2020 container, P3 D65 limited") : QStringLiteral("Rec.2020");
}
QString codec_words(const DeliverChoice& c) {
    if (c.bits == 16) return QStringLiteral("RGB 16-bit");
    if (c.codec == "hevc10") return c.encoding == "hlg" ? QStringLiteral("HEVC HLG (Main 10)") : QStringLiteral("HEVC HDR10 (Main 10)");
    if (c.dnx()) return (c.codec == "dnxhr_hqx" ? QStringLiteral("DNxHR HQX %1-bit") : QStringLiteral("DNxHR 444 %1-bit")).arg(c.bits);
    if (c.bits == 12) return QStringLiteral("ProRes 4444 XQ 12-bit");
    if (c.codec == "prores4444xq") return QStringLiteral("ProRes 4444 XQ");
    return c.codec == "prores4444" ? QStringLiteral("ProRes 4444") : QStringLiteral("ProRes 422 HQ");
}
QString movie_container(const DeliverChoice& c) {
    return render_ext(c).toUpper() + (c.dnx() && c.bits != 16 ? QStringLiteral(" OP1a — ") : QStringLiteral(" — ")) + codec_words(c);
}
}  // namespace

QString deliver_encoding_words(const DeliverChoice& c) {
    if (c.encoding == "pq") return c.pq_peak != 1000 ? QStringLiteral("PQ %1").arg(c.pq_peak) : QStringLiteral("PQ");
    if (c.encoding == "hlg") return QStringLiteral("HLG");
    if (c.encoding == "sdr") return QStringLiteral("SDR Rec.709");
    return c.encoding == "logc4" ? QStringLiteral("LogC4") : QStringLiteral("ACEScct");
}

DeliverSignal deliver_signal(const DeliverChoice& c, bool aces_source) {
    if (c.output == "movie")
        return {movie_container(c), encoding_transfer(c.encoding, aces_source, c.pq_peak), encoding_primaries(c.encoding, aces_source)};
    if (!aces_source) {   // the analytic master, in the words it always had
        if (c.gamut == "acescg")
            return {QStringLiteral("OpenEXR — ACEScg"), QStringLiteral("linear (scene-referred)"), QStringLiteral("AP1 (ACEScg)")};
        if (c.gamut == "rec709")
            return {QStringLiteral("OpenEXR — linear Rec.709"), QStringLiteral("linear (scene-referred)"), QStringLiteral("Rec.709")};
        const bool ap0 = c.gamut != "linear";
        return {ap0 ? QStringLiteral("OpenEXR — ACES 2065-1") : QStringLiteral("OpenEXR — linear Rec.2020"),
                QStringLiteral("linear (scene-referred)"), ap0 ? QStringLiteral("AP0 (ST 2065-4)") : QStringLiteral("Rec.2020")};
    }
    if (c.encoded_image())
        return {c.image_label() + QStringLiteral(" RGB"), encoding_transfer(c.encoding, true, c.pq_peak), encoding_primaries(c.encoding, true)};
    const QString depth = c.image == "exr16" ? QStringLiteral("half") : QStringLiteral("float");
    const bool ap0 = c.gamut == "ap0";
    return {QStringLiteral("EXR %1 — %2").arg(depth, ap0 ? QStringLiteral("ACES 2065-1 (ST 2065-4)") : QStringLiteral("ACEScg")),
            QStringLiteral("linear (scene-referred)"),
            ap0 ? QStringLiteral("AP0 · mask in mask/") : QStringLiteral("AP1 (ACEScg) · mask channel")};
}

QString deliver_pipe_label(const DeliverChoice& c, bool aces_source) {
    QString what;
    if (c.output == "movie") {
        what = codec_words(c) + " " + render_ext(c).toUpper();
        what += QStringLiteral(", ") + deliver_encoding_words(c);
    } else if (!aces_source) {
        return {};   // the analytic EXR: the pipe's own words
    } else if (c.encoded_image()) {
        what = c.image_label() + ", " + deliver_encoding_words(c);
    } else {
        what = (c.gamut == "ap0" ? QStringLiteral("ACES 2065-1 EXR, ") : QStringLiteral("ACEScg EXR, ")) +
               (c.image == "exr16" ? QStringLiteral("half") : QStringLiteral("float32"));
    }
    return aces_source ? QStringLiteral("learned ACES 2.0 → ") + what : what;
}

RenderPath parse_render_path(const QString& raw) {
    RenderPath p;
    QString path = QDir::fromNativeSeparators(raw.trimmed());
    const int slash = int(path.lastIndexOf('/'));
    QString file = slash >= 0 ? path.mid(slash + 1) : path;
    p.dir = slash >= 0 ? path.left(slash) : QString();
    if (p.dir.isEmpty() && slash == 0) p.dir = "/";
    static const QRegularExpression numbered(R"(^(.*?)([._]?)(#+|%0?(\d+)d)\.([A-Za-z0-9]+)$)");
    static const QRegularExpression plain(R"(^(.+)\.([A-Za-z0-9]+)$)");
    if (const auto m = numbered.match(file); m.hasMatch()) {
        p.name = m.captured(1);
        p.separator = m.captured(2);
        const QString hashes = m.captured(3);
        p.padding = hashes.startsWith('#') ? int(hashes.size()) : std::max(1, m.captured(4).toInt());
        p.ext = m.captured(5).toLower();
    } else if (const auto m2 = plain.match(file); m2.hasMatch()) {
        p.name = m2.captured(1);
        p.ext = m2.captured(2).toLower();
    } else {
        p.name = file;
    }
    p.padding = std::clamp(p.padding, 0, 10);
    return p;
}

QString compose_render_path(const RenderPath& p) {
    QString file = p.name;
    if (p.padding > 0) file += p.separator + QString(p.padding, '#');
    if (!p.ext.isEmpty()) file += "." + p.ext;
    if (p.dir.isEmpty()) return file;
    return QDir::toNativeSeparators(p.dir + (p.dir.endsWith('/') ? QString() : QStringLiteral("/")) + file);
}

QString render_ext(const DeliverChoice& c) {
    if (c.output == "movie" && c.bits != 16 && c.dnx()) return QStringLiteral("mxf");
    if (c.output == "movie") return c.codec == "hevc10" && c.bits != 16 ? QStringLiteral("mp4") : QStringLiteral("mov");
    if (c.image == "tiff16") return QStringLiteral("tif");
    return c.dpx() ? QStringLiteral("dpx") : QStringLiteral("exr");
}

QString deliver_button_text(const DeliverChoice& c, bool aces_source) {
    if (c.output == "movie") return aces_source ? QStringLiteral("Render ") + render_ext(c).toUpper() : QStringLiteral("Export MOV");
    if (!aces_source) return QStringLiteral("Master EXR");
    if (c.image == "tiff16") return QStringLiteral("Render TIFF");
    return c.dpx() ? QStringLiteral("Render DPX") : QStringLiteral("Render EXR");
}

}  // namespace rudra::app
