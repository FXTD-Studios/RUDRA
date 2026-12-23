#include "batch_queue.hpp"
#include "paths.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <map>

#include "aces_engine.hpp"
#include "aces_master.hpp"
#include "batch_preflight.hpp"

namespace fs = std::filesystem;

namespace rudra::app {
namespace {

QString qp(const fs::path& p) { return from_path(p); }
fs::path pq(const QString& s) { return to_path(s); }

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// "SH010.1001" -> ("SH010.", 1001); a stem without trailing digits -> nullopt.
std::optional<std::pair<std::string, long long>> numbered(const std::string& stem) {
    std::size_t i = stem.size();
    while (i > 0 && std::isdigit(static_cast<unsigned char>(stem[i - 1]))) --i;
    if (i == stem.size() || stem.size() - i > 12) return std::nullopt;
    return std::pair{stem.substr(0, i), std::stoll(stem.substr(i))};
}

QString title_of_prefix(const std::string& prefix, const fs::path& folder) {
    std::string t = prefix;
    while (!t.empty() && (t.back() == '.' || t.back() == '_' || t.back() == '-' || t.back() == ' ')) t.pop_back();
    return QString::fromStdString(t.empty() ? folder.filename().string() : t);
}

// Movies one each; stills grouped by (folder, prefix, extension) when numbered.
void group(const std::vector<fs::path>& files, std::vector<BatchShot>& out) {
    struct Group {
        fs::path folder;
        std::string prefix;
        std::vector<std::pair<long long, fs::path>> frames;
    };
    std::vector<Group> groups;
    std::map<std::string, std::size_t> by_key;
    std::vector<std::pair<std::size_t, BatchShot>> order;   // (position, shot) for movies and lone stills
    std::vector<std::size_t> group_pos;
    std::size_t pos = 0;
    for (const auto& f : files) {
        ++pos;
        if (is_aces_video(f)) {
            order.push_back({pos, BatchShot{qp(f.filename()), "movie", {f}}});
            continue;
        }
        if (!is_aces_still(f)) continue;
        const auto n = numbered(f.stem().string());
        if (!n) {
            order.push_back({pos, BatchShot{qp(f.filename()), "still", {f}}});
            continue;
        }
        const std::string key = lower(f.parent_path().string()) + "|" + lower(n->first) + "|" + lower(f.extension().string());
        auto it = by_key.find(key);
        if (it == by_key.end()) {
            it = by_key.emplace(key, groups.size()).first;
            groups.push_back({f.parent_path(), n->first, {}});
            group_pos.push_back(pos);
        }
        groups[it->second].frames.push_back({n->second, f});
    }
    for (std::size_t g = 0; g < groups.size(); ++g) {
        auto& fr = groups[g].frames;
        std::sort(fr.begin(), fr.end(), [](const auto& a, const auto& b) { return a.first < b.first || (a.first == b.first && a.second < b.second); });
        if (fr.size() == 1) {
            order.push_back({group_pos[g], BatchShot{qp(fr.front().second.filename()), "still", {fr.front().second}}});
            continue;
        }
        BatchShot s{title_of_prefix(groups[g].prefix, groups[g].folder), "sequence", {}};
        for (const auto& [num, p] : fr) s.sources.push_back(p);
        order.push_back({group_pos[g], std::move(s)});
    }
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& [p, s] : order) out.push_back(std::move(s));
}

std::vector<fs::path> files_in(const fs::path& dir) {
    std::vector<fs::path> f;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec))
        if (e.is_regular_file(ec)) f.push_back(e.path());
    std::sort(f.begin(), f.end());
    return f;
}

QJsonObject choice_json_impl(const DeliverChoice& c) {
    return {{"output", c.output}, {"image", c.image}, {"gamut", c.gamut}, {"encoding", c.encoding}, {"pq_peak", c.pq_peak}, {"bits", c.bits},
            {"codec", c.codec}, {"keep_exr", c.keep_exr}, {"mattes", c.mattes}, {"brackets", c.brackets}, {"fps", c.fps}, {"ai_fill", c.ai_fill},
            // 1.3 (24 Nov 2026, audit): the Output size and the EXR compression go into the queue file too: before
            // this a shot queued at 2x or UHD came back at the source's size after a restart.
            {"size", c.size}, {"exr_compression", c.exr_compression},
            {"ai", QJsonObject{{"tau_high", c.ai.tau_high}, {"tau_low", c.ai.tau_low}, {"seed", c.ai.seed}, {"steps", c.ai.steps}, {"brightness", c.ai.brightness},
                               {"prompt_highlight", c.ai.prompt_highlight}, {"prompt_shadow", c.ai.prompt_shadow},
                               {"prompt_strength", c.ai.prompt_strength}, {"shape_gain", c.ai.shape_gain},
                               {"region", c.ai.region_json}, {"fallback", c.ai.fallback}, {"keep_master_layer", c.ai.keep_master_layer}}}};
}

DeliverChoice choice_from_impl(const QJsonObject& o) {
    DeliverChoice c;
    c.output = o.value("output").toString(c.output);
    c.image = o.value("image").toString(c.image);
    c.gamut = o.value("gamut").toString(c.gamut);
    c.encoding = o.value("encoding").toString(c.encoding);
    c.pq_peak = o.value("pq_peak").toInt(c.pq_peak);
    c.bits = o.value("bits").toInt(c.bits);
    c.codec = o.value("codec").toString(c.codec);
    c.keep_exr = o.value("keep_exr").toBool(c.keep_exr);
    c.mattes = o.value("mattes").toBool(false);
    c.brackets = o.value("brackets").toBool(false);
    c.fps = o.value("fps").toDouble(c.fps);
    c.ai_fill = o.value("ai_fill").toBool(false);
    c.size = o.value("size").toString(c.size);                                  // 1.3
    c.exr_compression = o.value("exr_compression").toString(c.exr_compression);  // 1.3
    const QJsonObject ai = o.value("ai").toObject();
    c.ai.tau_high = ai.value("tau_high").toInt(c.ai.tau_high);
    c.ai.tau_low = ai.value("tau_low").toInt(c.ai.tau_low);
    c.ai.seed = ai.value("seed").toInt(c.ai.seed);
    c.ai.steps = ai.value("steps").toInt(c.ai.steps);
    c.ai.brightness = ai.value("brightness").toDouble(c.ai.brightness);
    c.ai.prompt_highlight = ai.value("prompt_highlight").toString();
    c.ai.prompt_shadow = ai.value("prompt_shadow").toString();
    c.ai.prompt_strength = std::clamp(ai.value("prompt_strength").toDouble(1.0), 0.0, 2.0);
    c.ai.shape_gain = std::clamp(ai.value("shape_gain").toDouble(1.0), 0.0, 2.0);
    c.ai.region_json = ai.value("region").toString();
    c.ai.fallback = ai.value("fallback").toBool(false);
    c.ai.keep_master_layer = ai.value("keep_master_layer").toBool(false);   // 1.5
    return c;
}

}  // namespace

std::vector<BatchShot> batch_shots_from(const std::vector<fs::path>& paths) {
    std::vector<BatchShot> out;
    std::vector<fs::path> loose;
    auto flush = [&] {
        group(loose, out);
        loose.clear();
    };
    for (const auto& p : paths) {
        std::error_code ec;
        if (!fs::is_directory(p, ec)) {
            loose.push_back(p);
            continue;
        }
        flush();
        group(files_in(p), out);
        std::vector<fs::path> subs;
        for (const auto& e : fs::directory_iterator(p, ec))
            if (e.is_directory(ec)) subs.push_back(e.path());
        std::sort(subs.begin(), subs.end());
        for (const auto& s : subs) {
            std::vector<BatchShot> inner;
            group(files_in(s), inner);
            // A sub-folder that is one sequence is named after the folder.
            if (inner.size() == 1 && inner.front().kind == "sequence") inner.front().title = qp(s.filename());
            for (auto& x : inner) out.push_back(std::move(x));
        }
    }
    flush();
    return out;
}

fs::path batch_shot_folder(const fs::path& root, const QString& name) {
    std::error_code ec;
    fs::path out = root / pq(name);
    for (int k = 2; fs::exists(out, ec) && k < 1000; ++k) out = root / pq(QStringLiteral("%1_v%2").arg(name).arg(k, 3, 10, QLatin1Char('0')));
    return fs::exists(out, ec) ? fs::path() : out;
}

QString batch_clean_name(const QString& title) {
    QString n = title.trimmed();
    // "clip.mov" / "plate.png": the name without the media extension.
    if (const fs::path p = pq(n); p.has_extension() && (is_aces_video(p) || is_aces_still(p))) n = qp(p.stem());
    for (QChar& c : n)
        if (!((c.isLetterOrNumber() && c.unicode() < 128) || c == '_' || c == '-' || c == '.' || c == ' ')) c = '_';
    n = n.trimmed();
    while (n.endsWith('.') || n.endsWith(' ')) n.chop(1);
    return n.left(120);
}

QJsonObject BatchJob::to_json() const {
    QJsonArray src;
    for (const auto& s : shot.sources) src.append(qp(s));
    return {{"id", id}, {"title", shot.title}, {"kind", shot.kind}, {"sources", src}, {"choice", choice_json_impl(choice)},
            {"render_dir", render_dir}, {"name", name}, {"start", start},
            {"trims", QJsonObject{{"strength", strength}, {"saturation", saturation}, {"peak_nits", peak_nits},
                                  {"exposure_ev", exposure_ev}, {"contrast", contrast}}},
            {"timecode", timecode}, {"reel", reel}, {"source_display", source_display}, {"edl", edl}, {"first", first}, {"last", last}, {"maxcll", maxcll},
            {"maxfall", maxfall}, {"status", status}, {"done", done},
            {"total", total}, {"out", out}, {"error", error}, {"note", note}, {"analytic", analytic}, {"request", request},
            {"steady", steady}, {"input_overrides", input_overrides}, {"movie_format", movie_format}};
}

std::optional<BatchJob> BatchJob::from_json(const QJsonObject& o) {
    BatchJob j;
    j.id = o.value("id").toString();
    j.shot.title = o.value("title").toString();
    j.shot.kind = o.value("kind").toString("still");
    for (const auto& s : o.value("sources").toArray()) j.shot.sources.push_back(pq(s.toString()));
    if (j.id.isEmpty() || j.shot.sources.empty()) return std::nullopt;
    j.choice = choice_from_impl(o.value("choice").toObject());
    j.render_dir = o.value("render_dir").toString();
    j.name = o.value("name").toString();
    j.start = o.value("start").toInt(1001);
    const QJsonObject t = o.value("trims").toObject();
    j.strength = t.value("strength").toDouble(1.0);
    j.saturation = t.value("saturation").toDouble(1.0);
    j.peak_nits = t.value("peak_nits").toDouble(0.0);
    j.exposure_ev = t.value("exposure_ev").toDouble(0.0);
    j.contrast = t.value("contrast").toDouble(1.0);
    j.timecode = o.value("timecode").toString();
    j.reel = o.value("reel").toString();
    j.source_display = o.value("source_display").toString("bt1886");
    j.edl = o.value("edl").toObject();
    j.first = o.value("first").toInt(-1);
    j.last = o.value("last").toInt(-1);
    j.maxcll = o.value("maxcll").toDouble();
    j.maxfall = o.value("maxfall").toDouble();
    j.status = o.value("status").toString("pending");
    j.done = o.value("done").toInt();
    j.total = o.value("total").toInt();
    j.out = o.value("out").toString();
    j.error = o.value("error").toString();
    j.note = o.value("note").toString();
    j.analytic = o.value("analytic").toBool(false);
    j.choice.source = j.analytic ? "analytic" : "aces";
    j.request = o.value("request").toString();
    j.steady = o.value("steady").toBool(true);
    j.input_overrides = o.value("input_overrides").toObject();
    j.movie_format = o.value("movie_format").toString();
    return j;
}

std::vector<QueueEntry> batch_export_entries(const QStringList& lines, QStringList* gone) {
    std::vector<QueueEntry> out;
    for (const QString& line : lines) {
        if (line.trimmed().isEmpty()) continue;
        const auto parts = line.split('\t');
        const QString file = parts.value(0).trimmed();
        const QString title = parts.size() > 1 ? parts.mid(1).join(' ') : QFileInfo(file).fileName();
        if (!file.isEmpty() && QFileInfo(file).isFile()) out.push_back({pq(file), title.toStdString()});
        else if (gone) gone->append(title.isEmpty() ? line : title);
    }
    return out;
}

bool batch_gpu_should_wait(int util_pct, int other_mb) { return other_mb >= kBatchGpuWaitMb || util_pct >= kBatchGpuWaitPct; }

QJsonObject batch_choice_json(const DeliverChoice& c) { return choice_json_impl(c); }
DeliverChoice batch_choice_from(const QJsonObject& o) { return choice_from_impl(o); }

// ---- presets (1.5, PLAN_1_4_BATCH step 4) ---------------------------------------

std::vector<BatchPreset> batch_builtin_presets() {
    std::vector<BatchPreset> v;
    auto add = [&](const char* name, auto set) {
        DeliverChoice c;
        c.source = "aces";
        c.output = "sequence";
        set(c);
        v.push_back({QString::fromUtf8(name), c, true});
    };
    add("ACES 2065-1 EXR, half (ZIP)", [](DeliverChoice& c) { c.image = "exr16"; c.gamut = "ap0"; c.exr_compression = "zip"; });
    add("ACEScg EXR, float32 (ZIP)", [](DeliverChoice& c) { c.image = "exr32"; c.gamut = "acescg"; c.exr_compression = "zip"; });
    add("ACEScg EXR, half (ZIP)", [](DeliverChoice& c) { c.image = "exr16"; c.gamut = "acescg"; c.exr_compression = "zip"; });
    add("ACES 2065-1 EXR, half + AI fill", [](DeliverChoice& c) {
        c.image = "exr16"; c.gamut = "ap0"; c.exr_compression = "zip"; c.ai_fill = true; });
    add("ProRes 4444 XQ, PQ 1000 nits", [](DeliverChoice& c) {
        c.output = "movie"; c.codec = "prores4444xq"; c.bits = 10; c.encoding = "pq"; c.pq_peak = 1000; });
    add("HDR10 MP4 (HEVC), PQ 1000 nits", [](DeliverChoice& c) {
        c.output = "movie"; c.codec = "hevc10"; c.bits = 10; c.encoding = "pq"; c.pq_peak = 1000; });
    add("DPX 10-bit, LogC4", [](DeliverChoice& c) { c.image = "dpx10"; c.encoding = "logc4"; });
    add("DPX 12-bit, LogC4", [](DeliverChoice& c) { c.image = "dpx12"; c.encoding = "logc4"; });
    add("DPX 16-bit, LogC4", [](DeliverChoice& c) { c.image = "dpx16"; c.encoding = "logc4"; });
    add("TIFF 16-bit, LogC4", [](DeliverChoice& c) { c.image = "tiff16"; c.encoding = "logc4"; });
    add("DNxHR HQX 10-bit MXF, LogC4", [](DeliverChoice& c) { c.output = "movie"; c.codec = "dnxhr_hqx"; });
    add("DNxHR 444 10-bit MXF, LogC4", [](DeliverChoice& c) { c.output = "movie"; c.codec = "dnxhr_444"; });
    if (movie12_available()) {
        add("ProRes 4444 XQ 12-bit, PQ 1000 nits (experimental)", [](DeliverChoice& c) {
            c.output = "movie"; c.codec = "prores4444xq"; c.bits = 12; c.encoding = "pq"; });
        add("DNxHR HQX 12-bit MXF, LogC4 (experimental)", [](DeliverChoice& c) {
            c.output = "movie"; c.codec = "dnxhr_hqx"; c.bits = 12; });
        add("DNxHR 444 12-bit MXF, LogC4 (experimental)", [](DeliverChoice& c) {
            c.output = "movie"; c.codec = "dnxhr_444"; c.bits = 12; });
    }
    return v;
}

QString batch_analytic_movie_format(const DeliverChoice& c) {
    if (c.codec == "hevc10" && c.encoding == "pq") return QStringLiteral("hdr10");
    return analytic_movie_format(c);
}

std::vector<BatchRowOutput> batch_row_outputs(const BatchJob& j, const QJsonArray& saved_presets) {
    std::vector<BatchRowOutput> v;
    const bool movie_shot = j.shot.kind == "movie";
    const QString frames = j.choice.output == "still" ? QStringLiteral("still") : QStringLiteral("sequence");
    if (j.analytic) {
        DeliverChoice exr = j.choice;
        exr.output = j.choice.output == "still" ? "still" : "sequence";
        exr.image = "exr32";
        exr.gamut = "ap0";
        exr.ai_fill = false;
        v.push_back({QStringLiteral("ACES 2065-1 EXR \u00b7 float") + (frames == QLatin1String("still") ? QStringLiteral(" \u00b7 still") : QString()), exr, false});
        if (movie_shot || j.shot.kind == "sequence") {   // 10 Dec 2026 (A2): a sequence's movie, from its mastered frames
            auto mov = [&](const char* name, const char* codec, const char* encoding) {
                DeliverChoice m = j.choice;
                m.output = "movie";
                m.codec = codec;
                m.encoding = encoding;
                m.bits = 10;
                m.pq_peak = 1000;
                m.ai_fill = false;
                v.push_back({QString::fromUtf8(name), m, true});
            };
            mov("HDR10 MP4 \u00b7 PQ", "hevc10", "pq");
            mov("HLG MP4 \u00b7 iPhone, YouTube", "hevc10", "hlg");
            mov("ProRes 4444 MOV \u00b7 PQ", "prores4444", "pq");
        }
        return v;
    }
    for (const auto& p : batch_presets(saved_presets)) {
        if (p.choice.output == "movie" && !movie_shot && j.shot.kind != "sequence") continue;   // a still makes no movie
        DeliverChoice c = p.choice;
        if (c.output != "movie" && j.choice.output == "still") c.output = "still";
        v.push_back({p.builtin ? p.name : p.name + QStringLiteral(" (yours)"), c, c.output == "movie"});
    }
    return v;
}

int batch_row_output_index(const BatchJob& j, const std::vector<BatchRowOutput>& outs) {
    const DeliverChoice& a = j.choice;
    for (std::size_t i = 0; i < outs.size(); ++i) {
        const DeliverChoice& b = outs[i].choice;
        if (a.output != b.output || a.ai_fill != b.ai_fill) continue;
        if (a.output == "movie") {
            if (j.analytic ? (j.movie_format.isEmpty() ? batch_analytic_movie_format(a) : j.movie_format) == batch_analytic_movie_format(b)
                           : (a.codec == b.codec && a.encoding == b.encoding && a.bits == b.bits && a.pq_peak == b.pq_peak))
                return int(i);
        } else if (j.analytic || (a.image == b.image && a.gamut == b.gamut && a.encoding == b.encoding)) {
            return int(i);
        }
    }
    return -1;
}

std::vector<BatchPreset> batch_presets(const QJsonArray& saved) {
    std::vector<BatchPreset> v = batch_builtin_presets();
    for (const auto& x : saved) {
        const QJsonObject o = x.toObject();
        const QString name = o.value("name").toString().trimmed();
        if (name.isEmpty() || std::any_of(v.begin(), v.end(), [&](const BatchPreset& p) { return p.name == name; })) continue;
        DeliverChoice c = batch_choice_from(o.value("choice").toObject());
        c.source = "aces";
        v.push_back({name, c, false});
    }
    return v;
}

QJsonArray batch_preset_saved(QJsonArray saved, const QString& name, const DeliverChoice* choice) {
    const QString n = name.trimmed();
    for (int i = saved.size() - 1; i >= 0; --i)
        if (saved.at(i).toObject().value("name").toString().trimmed() == n) saved.removeAt(i);
    if (choice && !n.isEmpty()) saved.append(QJsonObject{{"name", n}, {"choice", batch_choice_json(*choice)}});
    return saved;
}

DeliverChoice batch_effective(const BatchJob& j) {
    DeliverChoice c = j.choice;
    if (j.analytic) {
        c.source = "analytic";
        // A sheet export owns its codec. Do not refit it to the learned presets.
        c.image = "exr32";
        if (c.output == "movie") {
            const QString format = j.movie_format.isEmpty() ? batch_analytic_movie_format(c) : j.movie_format;
            c.codec = format == "hdr10" || format == "hlg" ? QStringLiteral("hevc10") : format.section('_', 0, 0);
            c.encoding = format == "hlg" ? QStringLiteral("hlg")
                         : format.contains('_') ? format.section('_', 1) : QStringLiteral("pq");
            c.bits = format == "ffv1rgb16" || format == "rgb16mov" ? 16 : 10;
            c.keep_exr = j.shot.kind == "sequence";
            c.ai_fill = false;
        }
        return c;
    }
    c.source = "aces";
    c = deliver_fit(c, true, j.shot.kind == "movie", j.shot.kind == "sequence");
    // EXR stills and sequences only: the batch has no movie-from-filled-frames step (the Deliver tab has).
    if (c.output == "movie" || !ai_fill_possible(c, true)) c.ai_fill = false;
    return c;
}

QString batch_output_text(const BatchJob& j) {
    const DeliverChoice c = batch_effective(j);
    QString t = deliver_pipe_label(c, false);   // the words without "learned ACES 2.0 →"
    if (j.analytic && c.output == "movie") {
        const QString format = j.movie_format.isEmpty() ? batch_analytic_movie_format(j.choice) : j.movie_format;
        const auto grade = QJsonDocument::fromJson(j.request.toUtf8()).object();
        t = format.toUpper() + QStringLiteral(" · ") + c.encoding.toUpper() + QStringLiteral(" · ") +
            grade.value("source_curve").toString("bt1886");
        if (j.first < 0) t += QStringLiteral(" · full shot");
    } else if (j.analytic) {
        const auto grade = QJsonDocument::fromJson(j.request.toUtf8()).object();
        t = grade.value("container").toString() == "linear" ? QStringLiteral("Linear Rec.2020 EXR, float32")
                                                            : QStringLiteral("ACES 2065-1 EXR, float32");
    } else if (t.isEmpty() || c.output != "movie") {
        if (c.encoded_image())
            t = c.image_label() + ", " + deliver_encoding_words(c);
        else
            t = (c.gamut == "acescg" ? QStringLiteral("ACEScg EXR, ") : QStringLiteral("ACES 2065-1 EXR, ")) +
                (c.image == "exr16" ? QStringLiteral("half") : QStringLiteral("float32"));
    }
    const QString frames = c.output == "still"
                               ? (j.first >= 0 ? QStringLiteral("frame %1").arg(j.first) : QStringLiteral("first frame"))
                           : c.output == "sequence" && j.first < 0 ? QStringLiteral("every frame")
                                                                   : QString();
    if (!frames.isEmpty()) t += QStringLiteral(" \u00b7 ") + frames;
    if (j.strength != 1.0 || j.saturation != 1.0 || j.peak_nits > 0 || j.exposure_ev != 0.0 || j.contrast != 1.0)
        t += QStringLiteral(" \u00b7 trimmed");
    if (c.ai_fill) t += QStringLiteral(" + AI fill");
    if (j.analytic) t += QStringLiteral(" \u00b7 analytic");
    // 1.5: say so when a movie was asked for but one still cannot make one (it renders an EXR still instead).
    if (j.choice.output == "movie" && c.output != "movie") t += QStringLiteral(" (a movie needs a movie or a sequence)");
    return t;
}

bool batch_format_differs(const DeliverChoice& a, const DeliverChoice& b) {
    return a.output != b.output || a.image != b.image || a.gamut != b.gamut || a.encoding != b.encoding ||
           a.pq_peak != b.pq_peak || a.bits != b.bits || a.codec != b.codec || a.keep_exr != b.keep_exr ||
           a.exr_compression != b.exr_compression || a.size != b.size;
}

QJsonObject batch_request(const BatchJob& j, QString* why) {
    auto refuse = [why](const QString& w) {
        if (why) *why = w;
        return QJsonObject{};
    };
    if (j.render_dir.trimmed().isEmpty()) return refuse(QStringLiteral("No render folder."));
    if (j.choice.output == "movie" && j.choice.bits == 12) {
        if (j.analytic || !j.choice.supports_movie12())
            return refuse(QStringLiteral("12-bit movies require learned ACES and ProRes XQ or DNxHR."));
        if (!movie12_available()) return refuse(QStringLiteral("12-bit export needs rudra-12."));
    }
    QString name = batch_clean_name(j.name);
    if (name.isEmpty()) name = batch_clean_name(j.shot.title);
    if (name.isEmpty()) name = QStringLiteral("master");
    std::error_code ec;
    for (const auto& s : j.shot.sources)
        if (!fs::exists(s, ec)) return refuse(QStringLiteral("Missing: ") + qp(s));
    const fs::path root = pq(j.render_dir.trimmed());
    fs::create_directories(root, ec);
    if (!fs::is_directory(root, ec)) return refuse(QStringLiteral("The render folder cannot be made: ") + j.render_dir);
    const fs::path out = batch_shot_folder(root, name);   // 1.5 final: <root>/<shot>, then <shot>_v002 ...
    if (out.empty()) return refuse(QStringLiteral("Too many renders called %1 here.").arg(name));
    name = qp(out.filename());   // the files carry the folder's name: SH010_v002/SH010_v002.1001.exr
    const DeliverChoice c = batch_effective(j);
    QJsonObject req = aces_deliver_fields(c);
    QJsonArray sources;
    if (j.shot.kind == "movie") {
        sources.append(qp(j.shot.sources.front()));
        if (c.output == "still") req["frames"] = QJsonArray{std::max(j.first, 0)};
        else if (j.first >= 0) req["range"] = QJsonArray{j.first, j.last};
    } else if (c.output == "still") {
        sources.append(qp(j.shot.sources.front()));
    } else {
        for (const auto& s : j.shot.sources) sources.append(qp(s));
    }
    if (j.shot.kind != "movie") req["fps"] = c.fps;   // frames have no clock: their rate, for the movie and the timecode
    req["op"] = "master";
    req["sources"] = sources;
    req["out"] = qp(out);
    req["name"] = name;
    req["start"] = j.start;
    {   // the Deliver tab's frame numbering, so a batch render relinks like a Deliver one
        QSettings st;
        req["padding"] = std::clamp(st.value("deliver/renderPadding", 4).toInt(), 1, 10);
        const QString sep = st.value("deliver/renderSeparator", ".").toString();
        req["separator"] = (sep == "." || sep == "_" || sep.isEmpty()) ? sep : QStringLiteral(".");
    }
    if (const QJsonObject t = aces_trims_fields(j.strength, j.saturation, j.peak_nits, j.exposure_ev, j.contrast); !t.isEmpty())
        req["trims"] = t;
    if (!j.timecode.isEmpty()) req["timecode"] = j.timecode;
    if (!j.reel.isEmpty()) req["reel"] = j.reel;
    if (j.source_display != "bt1886" && !j.source_display.isEmpty()) req["source_display"] = j.source_display;
    if (!j.edl.isEmpty()) req["edl_event"] = j.edl;   // into provenance.json, for the conform
    return req;
}

namespace {
// A folder's pictures in the order rudra/genfill/decode.py reads them: sorted(p for p in folder.iterdir() if
// p.suffix.lower() in FRAME_EXT). Python orders paths by their names' code points, lower-cased on Windows.
std::vector<fs::path> fill_folder_frames(const fs::path& folder) {
    static const char* const kFrameExt[] = {".png", ".tif", ".tiff", ".jpg", ".jpeg", ".dpx", ".bmp", ".exr"};
    std::vector<std::pair<QList<uint>, fs::path>> named;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(folder, ec)) {
        const QString ext = qp(e.path().extension()).toLower();
        if (std::none_of(std::begin(kFrameExt), std::end(kFrameExt), [&](const char* x) { return ext == QLatin1String(x); })) continue;
        QString name = qp(e.path().filename());
#ifdef _WIN32
        name = name.toLower();
#endif
        named.push_back({name.toUcs4(), e.path()});
    }
    std::sort(named.begin(), named.end(), [](const auto& a, const auto& b) {
        return std::lexicographical_compare(a.first.begin(), a.first.end(), b.first.begin(), b.first.end());
    });
    std::vector<fs::path> out;
    for (auto& n : named) out.push_back(std::move(n.second));
    return out;
}
}  // namespace

std::optional<BatchFillSource> batch_fill_source(const BatchJob& j, QString* why) {
    auto refuse = [why](const QString& w) -> std::optional<BatchFillSource> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (j.shot.sources.empty()) return refuse(QStringLiteral("The shot has no source to fill from."));
    BatchFillSource out;
    out.condition = j.analytic ? QStringLiteral("bt1886") : QStringLiteral("aces");
    // The frames the master holds, as the two routes pick them (batch_run_analytic; batch_request).
    const bool still = (j.analytic ? j.choice.output : batch_effective(j).output) == "still";
    if (j.shot.kind == "movie") {
        out.source = qp(j.shot.sources.front());
        out.start = j.analytic ? (j.first >= 0 && j.last >= j.first ? j.first : 0) : std::max(j.first, 0);
        return out;
    }
    const int n_all = int(j.shot.sources.size());
    int a = 0, b = n_all - 1;
    if (j.analytic && j.first >= 0 && j.last >= j.first) a = std::clamp(j.first, 0, n_all - 1), b = std::clamp(j.last, a, n_all - 1);
    if (still) b = a;
    const fs::path folder = j.shot.sources[std::size_t(a)].parent_path();
    const std::vector<fs::path> listed = fill_folder_frames(folder);
    const auto same = [](const fs::path& x, const fs::path& y) {
#ifdef _WIN32
        return qp(x).compare(qp(y), Qt::CaseInsensitive) == 0;
#else
        return x == y;
#endif
    };
    const auto at = std::find_if(listed.begin(), listed.end(), [&](const fs::path& p) { return same(p, j.shot.sources[std::size_t(a)]); });
    if (at == listed.end())
        return refuse(QStringLiteral("AI fill does not read %1 (it reads PNG, TIFF, JPEG, DPX, BMP and EXR frames).")
                          .arg(qp(j.shot.sources[std::size_t(a)].filename())));
    const std::size_t first = std::size_t(at - listed.begin());
    for (int k = 0; k <= b - a; ++k)
        if (first + std::size_t(k) >= listed.size() || !same(listed[first + std::size_t(k)], j.shot.sources[std::size_t(a + k)]))
            return refuse(QStringLiteral("The folder %1 holds other pictures among this shot's frames, so the fill cannot tell "
                                         "which frame is which. Put the shot's frames in a folder of their own.")
                              .arg(QDir::toNativeSeparators(qp(folder))));
    out.source = qp(folder);
    out.start = int(first);
    return out;
}

// ---- the queue ----------------------------------------------------------------

BatchQueue::BatchQueue(fs::path file) : file_(std::move(file)) { load(); }

void BatchQueue::load() {
    QFile f(qp(file_));
    if (!f.open(QIODevice::ReadOnly)) return;
    QJsonParseError err{};
    const QJsonDocument d = QJsonDocument::fromJson(f.readAll(), &err);
    f.close();
    if (err.error != QJsonParseError::NoError || !d.isObject()) {
        // Never written over (28 Oct 2026 review): kept aside, and the window says so.
        const QString aside = qp(file_) + ".corrupt-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
        QFile::rename(qp(file_), aside);
        load_warning_ = QStringLiteral("The queue file could not be read (%1); it was kept as %2 and a new queue started.")
                            .arg(err.errorString(), QDir::toNativeSeparators(aside));
        return;
    }
    const QJsonArray a = d.object().value("jobs").toArray();
    for (const auto& v : a)
        if (auto j = BatchJob::from_json(v.toObject())) {
            if (j->status == "filling") {   // the app stopped during the AI fill: the master is there
                j->status = "done";
                j->note = QStringLiteral("AI fill interrupted");
            } else if (j->status == "running") {   // the app stopped while it ran: its partial render stays named
                j->status = "pending";
                j->note = j->out.isEmpty() ? QStringLiteral("interrupted")
                                           : QStringLiteral("interrupted: the partial render is in %1 (the next run writes a new folder)")
                                                 .arg(QDir::toNativeSeparators(j->out));
            }
            jobs_.push_back(std::move(*j));
        }
}

void BatchQueue::save() const {
    std::error_code ec;
    fs::create_directories(file_.parent_path(), ec);
    QJsonArray a;
    for (const auto& j : jobs_) a.append(j.to_json());
    QSaveFile f(qp(file_));
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(QJsonObject{{"version", 1}, {"jobs", a}}).toJson());
    f.commit();
}

void BatchQueue::touch() {
    save();
    if (changed) changed();
}

BatchJob* BatchQueue::find(const QString& id) {
    for (auto& j : jobs_)
        if (j.id == id) return &j;
    return nullptr;
}

std::vector<QString> BatchQueue::add(const std::vector<BatchShot>& shots, const DeliverChoice& choice,
                                     const QString& render_dir, int start, BatchTrims trims) {
    std::vector<QString> ids;
    for (const auto& s : shots) {
        BatchJob j;
        j.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        j.shot = s;
        j.choice = choice;
        j.choice.source = j.analytic ? "analytic" : "aces";   // 1.5 final: an analytic shot stays analytic
        j.movie_format.clear();                                 // the new choice says the format
        j.render_dir = render_dir;
        j.name = batch_clean_name(s.title);
        j.start = start;
        j.strength = trims.strength;
        j.saturation = trims.saturation;
        j.peak_nits = trims.peak_nits;
        j.exposure_ev = trims.exposure_ev;
        j.contrast = trims.contrast;
        ids.push_back(j.id);
        jobs_.push_back(std::move(j));
    }
    if (!ids.empty()) touch();
    return ids;
}

void BatchQueue::remove(const std::vector<QString>& ids) {
    const auto before = jobs_.size();
    std::erase_if(jobs_, [&](const BatchJob& j) {
        return j.status != "running" && j.status != "filling" && std::find(ids.begin(), ids.end(), j.id) != ids.end();
    });
    if (jobs_.size() != before) touch();
}

void BatchQueue::move(const QString& id, int delta) {
    for (std::size_t i = 0; i < jobs_.size(); ++i)
        if (jobs_[i].id == id) {
            const long long k = static_cast<long long>(i) + delta;
            if (k < 0 || k >= static_cast<long long>(jobs_.size())) return;
            std::swap(jobs_[i], jobs_[std::size_t(k)]);
            touch();
            return;
        }
}

void BatchQueue::apply(const std::vector<QString>& ids, const DeliverChoice& choice, const QString& render_dir, int start,
                       std::optional<BatchTrims> trims) {
    bool any = false;
    for (auto& j : jobs_) {
        if (j.status == "running" || j.status == "filling" ||
            (!ids.empty() && std::find(ids.begin(), ids.end(), j.id) == ids.end())) continue;
        j.choice = choice;
        j.choice.source = j.analytic ? "analytic" : "aces";
        j.movie_format.clear();
        if (!render_dir.isEmpty()) j.render_dir = render_dir;
        if (start >= 0) j.start = start;
        if (trims)
            j.strength = trims->strength, j.saturation = trims->saturation, j.peak_nits = trims->peak_nits,
            j.exposure_ev = trims->exposure_ev, j.contrast = trims->contrast;
        any = true;
    }
    if (any) touch();
}

int BatchQueue::set_render_dir(const QString& render_dir, const std::vector<QString>& ids) {
    const QString d = render_dir.trimmed();
    if (d.isEmpty()) return 0;
    int n = 0;
    for (auto& j : jobs_) {
        if (j.status != "pending" || j.render_dir == d) continue;
        if (!ids.empty() && std::find(ids.begin(), ids.end(), j.id) == ids.end()) continue;
        j.render_dir = d;
        ++n;
    }
    if (n) touch();
    return n;
}

void BatchQueue::rename(const QString& id, const QString& name) {
    if (auto* j = find(id); j && j->status != "running") {
        j->name = batch_clean_name(name);
        touch();
    }
}

bool BatchQueue::set_range(const QString& id, int first, int last) {
    BatchJob* j = find(id);
    if (!j || (j->status == "running" || j->status == "filling")) return false;
    if (first < 0 || last < 0) {
        j->first = j->last = -1;
    } else {
        if (j->shot.kind != "movie" || last < first) return false;
        j->first = first;
        j->last = last;
    }
    touch();
    return true;
}

void BatchQueue::set_ai_fill(const std::vector<QString>& ids, bool on) {
    bool any = false;
    for (auto& j : jobs_)
        if (j.status != "running" && j.status != "filling" &&
            (ids.empty() ? j.status == "pending" : std::find(ids.begin(), ids.end(), j.id) != ids.end())) {
            j.choice.ai_fill = on;
            any = true;
        }
    if (any) touch();
}

void BatchQueue::retry(const std::vector<QString>& ids) {
    bool any = false;
    for (auto& j : jobs_)
        if (j.status != "running" && j.status != "filling" && j.status != "pending" &&
            (ids.empty() ? j.status != "done" : std::find(ids.begin(), ids.end(), j.id) != ids.end())) {
            j.status = "pending";
            j.done = j.total = 0;
            j.error.clear();
            j.note.clear();
            any = true;
        }
    if (any) touch();
}

void BatchQueue::clear_finished() {
    const auto before = jobs_.size();
    std::erase_if(jobs_, [](const BatchJob& j) { return j.status == "done"; });
    if (jobs_.size() != before) touch();
}

std::optional<QString> BatchQueue::next_pending() const {
    for (const auto& j : jobs_)
        if (j.status == "pending") return j.id;
    return std::nullopt;
}

// ---- the runner ---------------------------------------------------------------

BatchRunner::BatchRunner(BatchQueue& queue, std::function<AcesEngine*()> engine)
    : queue_(queue), engine_(std::move(engine)) {}

BatchRunner::~BatchRunner() { *alive_ = false; }

bool BatchRunner::start(QString* why) {
    auto refuse = [why](const QString& w) {
        if (why) *why = w;
        return false;
    };
    if (running_) return refuse(QStringLiteral("The queue is already rendering."));
    const auto first = queue_.next_pending();
    if (!first) return refuse(QStringLiteral("Nothing is waiting in the queue."));
    // 1.5 final: the next shot decides what is needed: the learned model for a learned shot, nothing for an analytic one.
    if (const BatchJob* j = queue_.find(*first); j && !can_run(*j))
        return refuse(j->analytic ? QStringLiteral("Analytic shots cannot be rendered in this build.")
                                  : QStringLiteral("The learned ACES 2.0 model is not loaded (Deliver > Learned ACES 2.0 master… loads it)."));
    running_ = true;
    stop_after_ = stop_now_ = false;
    if (log) log(QStringLiteral("Queue started"));
    run_next();
    return true;
}

bool BatchRunner::can_run(const BatchJob& j) const {
    if (j.analytic) return bool(analytic);
    AcesEngine* e = engine_ ? engine_() : nullptr;
    return e && e->state() == AcesEngine::State::Ready;
}

void BatchRunner::stop_after_current() {
    if (!running_) return;
    stop_after_ = true;
    if (waiting_gpu_ || checking_gpu_) {   // no shot in hand: the batch ends now
        waiting_gpu_ = checking_gpu_ = load_ready_ = false;
        ++wait_gen_;
        ++load_gen_;
        run_next();
        return;
    }
    if (changed) changed();
}

void BatchRunner::stop_now() {
    if (!running_) return;
    stop_after_ = stop_now_ = true;
    if (waiting_gpu_ || checking_gpu_) {
        waiting_gpu_ = checking_gpu_ = load_ready_ = false;
        ++wait_gen_;
        ++load_gen_;
        run_next();
        return;
    }
    if (analytic_stop_) analytic_stop_();   // 1.5 final: an analytic shot stops after its frame in hand
    else if (AcesEngine* e = engine_ ? engine_() : nullptr) e->cancel_master(request_id_);
    if (changed) changed();
}

void BatchRunner::run_next() {
    for (;;) {
        analytic_stop_ = {};
        const auto id = stop_after_ ? std::nullopt : queue_.next_pending();
        AcesEngine* e = engine_ ? engine_() : nullptr;
        const BatchJob* next = id ? queue_.find(*id) : nullptr;
        const bool analytic_next = next && next->analytic && analytic;   // 1.5 final: no model, no GPU lane
        if (!id || (!analytic_next && (!e || e->state() != AcesEngine::State::Ready || e->busy()))) {
            if (id && log)
                log(next && next->analytic ? QStringLiteral("Queue stopped: analytic shots cannot be rendered in this build")
                    : e && e->busy()       ? QStringLiteral("Queue stopped: ") + AcesEngine::busy_text()
                                           : QStringLiteral("Queue stopped: the learned ACES 2.0 model is not loaded"));
            running_ = false;
            waiting_gpu_ = checking_gpu_ = load_ready_ = false;
            ++load_gen_;
            wait_reason_.clear();
            if (gpu_lane) gpu_lane(false);
            current_.clear();
            if (log) log(stop_after_ ? QStringLiteral("Queue stopped") : QStringLiteral("Queue finished"));
            stop_after_ = stop_now_ = false;
            queue_.touch();
            if (changed) changed();
            return;
        }
        BatchJob* j = queue_.find(*id);
        if (analytic_next) {   // 1.5 final: the window renders it (the analytic reconstruction on the CPU)
            if (gpu_lane) gpu_lane(false);
            waiting_gpu_ = false;
            wait_reason_.clear();
            j->status = "running";
            j->note.clear();
            j->error.clear();
            j->done = 0;
            current_ = j->id;
            queue_.touch();
            const QString jid = j->id;
            const std::weak_ptr<bool> alive = alive_;
            QString why;
            auto stop = analytic(
                *j,
                [this, alive, jid](int done, int total) {
                    if (!(alive.lock() && *alive.lock())) return;
                    if (BatchJob* job = queue_.find(jid)) {
                        job->done = done;
                        if (total > 0) job->total = total;
                        if (changed) changed();
                    }
                },
                [this, alive, jid](const QJsonObject& o) {
                    if (!(alive.lock() && *alive.lock())) return;
                    if (BatchJob* job = queue_.find(jid); job && o.contains("out")) job->out = o.value("out").toString();
                    analytic_stop_ = {};
                    finished(jid, o);
                },
                &why);
            if (!stop) {
                if (BatchJob* job = queue_.find(jid)) {
                    job->status = "failed";
                    job->error = why;
                    if (log) log(job->shot.title + ": " + why);
                }
                current_.clear();
                queue_.touch();
                continue;
            }
            // done() may already have run (a job with nothing to do): only a job still in hand keeps its stop
            if (current_ == jid) {
                analytic_stop_ = std::move(stop);
                if (const BatchJob* job = queue_.find(jid); job && log)
                    log(job->shot.title + QStringLiteral(" (analytic) → ") + QDir::toNativeSeparators(job->out));
            }
            return;
        }
        // 1.5: the GPU lane waits while another program uses the GPU, or an export runs the model.
        {
            QString reason;
            std::pair<int, int> load{-1, -1};
            if (gpu_load) {
                load = gpu_load();
            } else if (gpu_load_async) {   // 1.5 (#57): nvidia-smi off the window's thread
                if (!load_ready_) {
                    const int gen = ++load_gen_;
                    const std::weak_ptr<bool> alive = alive_;
                    in_load_call_ = true;
                    gpu_load_async([this, alive, gen](std::pair<int, int> v) {
                        const auto a = alive.lock();
                        if (!a || !*a || gen != load_gen_) return;
                        load_ = v;
                        load_ready_ = true;
                        if (!in_load_call_ && running_) run_next();   // answered later: carry on from here
                    });
                    in_load_call_ = false;
                    if (!load_ready_) {   // the answer comes later
                        checking_gpu_ = true;
                        if (changed) changed();
                        return;
                    }
                }
                load = load_;
                load_ready_ = checking_gpu_ = false;
            }
            if (batch_gpu_should_wait(load.first, load.second))
                reason = QStringLiteral("another program is using it (%1 %, %2 MB)")
                             .arg(std::max(load.first, 0))
                             .arg(std::max(load.second, 0));
            if (reason.isEmpty() && gpu_lane && !gpu_lane(true)) reason = QStringLiteral("an export is running the model on it");
            if (!reason.isEmpty()) {
                if (gpu_lane) gpu_lane(false);
                if ((!waiting_gpu_ || reason.left(12) != wait_reason_.left(12)) && log)
                    log(QStringLiteral("Waiting for the GPU: %1. %2 starts when it is free.").arg(reason, j->shot.title));
                waiting_gpu_ = true;
                wait_reason_ = reason;
                const int gen = ++wait_gen_;
                const std::weak_ptr<bool> alive = alive_;
                if (changed) changed();
                QTimer::singleShot(std::max(gpu_wait_ms, 0), [this, alive, gen] {
                    if (alive.lock() && *alive.lock() && waiting_gpu_ && gen == wait_gen_ && running_) run_next();
                });
                return;
            }
            if (waiting_gpu_ && log) log(QStringLiteral("The GPU is free again"));
        }
        wait_reason_.clear();
        waiting_gpu_ = false;
        // 1.5: the shot's disk need against its drive's free space.
        if (free_bytes) {
            std::vector<BatchPreflightItem> items;
            std::vector<BatchPreflightDrive> drives;
            batch_preflight_gather({j}, &items, &drives);
            const double need = items.empty() ? -1.0 : batch_item_need_bytes(items.front());
            const qint64 free = free_bytes(j->render_dir.trimmed());
            if (need > 0 && free >= 0 && double(free) < need) {
                constexpr double GiB = 1024.0 * 1024.0 * 1024.0;
                j->status = "failed";
                j->error = QStringLiteral("Not enough disk: it writes about %1 GB and %2 has %3 GB free.")
                               .arg(need / GiB, 0, 'f', 1)
                               .arg(QDir::toNativeSeparators(j->render_dir.trimmed()))
                               .arg(double(free) / GiB, 0, 'f', 1);
                if (log) log(j->shot.title + ": " + j->error);
                queue_.touch();
                continue;
            }
        }
        QString why;
        const QJsonObject req = batch_request(*j, &why);
        if (req.isEmpty()) {
            j->status = "failed";
            j->error = why;
            if (log) log(j->shot.title + ": " + why);
            queue_.touch();
            continue;
        }
        j->status = "running";
        j->note.clear();
        j->error.clear();
        j->done = 0;
        j->total = batch_effective(*j).output == "still" ? 1
                   : j->shot.kind == "movie"              ? (j->first >= 0 ? j->last - j->first + 1 : 0)
                                                          : int(j->shot.sources.size());
        j->out = req.value("out").toString();
        current_ = j->id;
        queue_.touch();
        if (log) log(j->shot.title + " → " + QDir::toNativeSeparators(j->out));
        const QString jid = j->id;
        const std::weak_ptr<bool> alive = alive_;
        request_id_ = e->request(
            req,
            [this, alive, jid](const QJsonObject& o) {
                if (alive.lock() && *alive.lock()) finished(jid, o);
            },
            [this, alive, jid](const QJsonObject& o) {
                if (!(alive.lock() && *alive.lock())) return;
                if (BatchJob* job = queue_.find(jid)) {
                    const QJsonObject p = o.value("progress").toObject();
                    job->done = p.value("index").toInt();
                    job->total = p.value("total").toInt(job->total);
                    if (changed) changed();   // no save per frame
                }
            });
        return;
    }
}

void BatchRunner::finished(const QString& id, const QJsonObject& o) {
    if (BatchJob* j = queue_.find(id)) {
        if (!o.value("ok").toBool()) {
            j->status = "failed";
            j->error = (o.value("error").toString() + ' ' + o.value("detail").toString()).trimmed();
        } else if (o.value("cancelled").toBool()) {
            j->status = "stopped";
            j->done = o.value("frames").toInt();
        } else {
            j->status = "done";
            j->done = j->total = o.value("frames").toInt();
            j->maxcll = o.value("maxcll").toDouble();
            j->maxfall = o.value("maxfall").toDouble();
            const QString sound = o.value("audio_warning").toString();   // a track left out of the movie
            if (!sound.isEmpty()) j->note = sound;
            // Then the AI fill of this shot's master, when it is asked for (29 Oct 2026).
            if (batch_effective(*j).ai_fill && !stop_now_) {
                QString why;
                const std::weak_ptr<bool> alive = alive_;
                const QString jid = j->id;
                j->status = "filling";
                queue_.touch();
                if (changed) changed();
                if (fill && fill(*j, &why, [this, alive, jid, sound](bool ok, const QString& text) {
                        if (!(alive.lock() && *alive.lock())) return;
                        if (BatchJob* job = queue_.find(jid)) {
                            job->status = ok ? "done" : "failed";
                            job->note = ok ? QStringLiteral("AI fill done") : QString();
                            if (!sound.isEmpty()) job->note = job->note.isEmpty() ? sound : sound + QLatin1Char(' ') + job->note;
                            if (!ok) job->error = text;
                            if (log) log(job->shot.title + ": " + text);
                        }
                        current_.clear();
                        queue_.touch();
                        run_next();
                    }))
                    return;
                j->status = "done";
                j->note = (sound.isEmpty() ? QString() : sound + QLatin1Char(' ')) + QStringLiteral("AI fill not run: ") + (fill ? why : QStringLiteral("no AI fill here"));
            }
        }
        if (log) log(j->shot.title + ": " + j->status + (j->error.isEmpty() ? QString() : " (" + j->error + ")") +
                     (j->note.isEmpty() ? QString() : " (" + j->note + ")"));
    }
    current_.clear();
    queue_.touch();
    run_next();
}

}  // namespace rudra::app
