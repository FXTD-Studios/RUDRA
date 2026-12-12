// RUDRA 1.3 (24 Nov 2026): Reconstruct > Clean compression (clean_compression.hpp).
#include "clean_compression.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStorageInfo>
#include <QTimer>
#include <QApplication>
#include <QLabel>
#include <QPushButton>
#include <QSize>
#include <chrono>
#include <thread>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

#include "main_window.hpp"
#include "paths.hpp"
#include "live_scan.hpp"
#include "pixel_scan.hpp"
#include <QStackedWidget>
#include "rudra/core/block_grid.hpp"
#include "rudra/core/clip_fill.hpp"
#include "rudra/core/motion_clean.hpp"
#include "rudra/platform/process.hpp"
#ifdef RUDRA_HAVE_STILL_DECODE
#include "rudra/media/still.hpp"
#endif
#include "source_panel.hpp"
#include "dead_pixels_view.hpp"
#include "media_library.hpp"
#include "rudra/media/sequence.hpp"

namespace rudra::app {

QString clean_filter(int qp) {
    return qp > 0 ? QStringLiteral("spp=quality=3:qp=%1").arg(qp) : QString();
}

QStringList clean_probe_arguments(const QString& source, double seek_seconds) {
    QStringList a{"-hide_banner", "-v", "error", "-nostdin"};
    if (seek_seconds >= 0.0) a << "-ss" << QString::number(seek_seconds, 'f', 3);
    const int n = int(std::size(kCleanQps));
    QString g = QStringLiteral("[0:v]split=%1").arg(n);
    for (int i = 0; i < n; ++i) g += QStringLiteral("[s%1]").arg(i);
    QString stack;
    for (int i = 0; i < n; ++i) {
        const QString f = clean_filter(kCleanQps[i]);
        g += QStringLiteral(";[s%1]%2[c%1]").arg(i).arg(f.isEmpty() ? QStringLiteral("null") : f);
        stack += QStringLiteral("[c%1]").arg(i);
    }
    g += QStringLiteral(";%1vstack=inputs=%2,format=gray").arg(stack).arg(n);
    a << "-i" << source << "-frames:v" << "1" << "-filter_complex" << g << "-f" << "rawvideo" << "-pix_fmt" << "gray" << "-";
    return a;
}

std::vector<double> clean_stack_grids(const QByteArray& raw, int width, int height, int count) {
    std::vector<double> out;
    const qsizetype one = qsizetype(width) * height;
    if (width <= 0 || height <= 0 || count <= 0 || raw.size() < one * count) return out;
    const auto* p = reinterpret_cast<const std::uint8_t*>(raw.constData());
    for (int i = 0; i < count; ++i) out.push_back(block_grid(p + one * i, width, height, width));
    return out;
}

// ---- 1.5: the shadow clean ----------------------------------------------------------------------------------

QString shadow_clean_id(ShadowClean s) {
    switch (s) {
    case ShadowClean::Light: return QStringLiteral("light");
    case ShadowClean::Standard: return QStringLiteral("standard");
    case ShadowClean::Strong: return QStringLiteral("strong");
    default: return QStringLiteral("off");
    }
}

QString shadow_clean_label(ShadowClean s) {
    const QString id = shadow_clean_id(s);
    return id.left(1).toUpper() + id.mid(1);
}

std::optional<ShadowClean> parse_shadow_clean(const QString& id) {
    for (ShadowClean s : {ShadowClean::Off, ShadowClean::Light, ShadowClean::Standard, ShadowClean::Strong})
        if (id.compare(shadow_clean_id(s), Qt::CaseInsensitive) == 0) return s;
    return std::nullopt;
}

double shadow_block_grid(const std::uint8_t* luma, int width, int height, std::ptrdiff_t stride) {
    if (!luma || width < 16 || height < 16) return 1.0;
    // Code -> lifted display value, once per code.
    float lifted[256];
    bool shadow[256];
    for (int c = 0; c < 256; ++c) {
        const double n = std::clamp((c - 16.0) / 219.0, 0.0, 1.0);
        lifted[c] = float(std::pow(std::min(1.0, std::pow(n, 2.4) * 8.0), 1.0 / 2.4));
        shadow[c] = n < 0.25 && n > 0.01;
    }
    double on = 0, off = 0;
    std::size_t non = 0, noff = 0;
    for (int y = 0; y < height; ++y) {
        const std::uint8_t* r = luma + std::ptrdiff_t(y) * stride;
        const std::uint8_t* d = y + 1 < height ? r + stride : nullptr;
        for (int x = 0; x < width; ++x) {
            if (!shadow[r[x]]) continue;
            if (x + 1 < width && shadow[r[x + 1]]) {
                const double s = std::fabs(double(lifted[r[x + 1]]) - lifted[r[x]]);
                if (x % 8 == 7) on += s, ++non;
                else off += s, ++noff;
            }
            if (d && shadow[d[x]]) {
                const double s = std::fabs(double(lifted[d[x]]) - lifted[r[x]]);
                if (y % 8 == 7) on += s, ++non;
                else off += s, ++noff;
            }
        }
    }
    if (non < 200 || noff < 1000) return 1.0;
    // Flat inside its blocks (a codec's DC-only blocks): the steps elsewhere are floored at a tenth of an 8-bit code.
    const double inside = std::max(off / double(noff), 0.1 / 255.0);
    return std::min(10.0, (on / double(non)) / inside);
}

ShadowClean choose_shadow_clean(bool still, const QString& codec, double bits_per_pixel, int bit_depth, double whole_grid,
                                double shadow_grid) {
    int level = 0;
    const QString c = codec.toLower();
    const bool mezzanine = c.contains("prores") || c.contains("dnxh") || c == "ffv1" || c == "png" || c == "rawvideo" ||
                           c == "cfhd" || c == "v210" || c == "qtrle" || c == "utvideo" || c == "huffyuv";
    if (still) {
        level = whole_grid >= 1.30 ? 3 : whole_grid >= 1.15 ? 2 : whole_grid >= 1.05 ? 1 : 0;
    } else if (!mezzanine && bits_per_pixel > 0) {
        const bool modern = c.contains("hevc") || c.contains("h265") || c.contains("av1") || c.contains("vp9");
        const double eff = bits_per_pixel * (modern ? 1.5 : 1.0) * (bit_depth >= 10 ? 1.25 : 1.0);
        // Measured 4 Dec 2026 (file bits over frames x pixels): 10-bit HEVC masters 0.38-0.65 (scaled), web x264 CRF 28
        // 0.016-0.030, x265 CRF 30 0.012-0.026 (scaled), an 8-bit 1440p H.264 at 4.5 Mbps 0.050. Dark scenes compress
        // best, so they come out lowest: where the shadow clean is wanted most.
        level = eff >= 0.20 ? 0 : eff >= 0.06 ? 1 : eff >= 0.011 ? 2 : 3;
    }
    if (shadow_grid >= 1.15) level = std::min(3, level + 1);
    else if (level == 0 && shadow_grid >= 1.08) level = 1;
    return ShadowClean(level);
}

QString chroma_of(const QString& pix_fmt) {
    const QString p = pix_fmt.toLower();
    if (p.contains("444") || p.startsWith("gbr") || p.startsWith("rgb") || p.startsWith("bgr") || p.startsWith("argb") ||
        p.startsWith("abgr") || p.startsWith("rgba") || p.startsWith("bgra"))
        return QStringLiteral("444");
    if (p.contains("422")) return QStringLiteral("422");
    return QStringLiteral("420");
}

QString clean_graph(int qp, ShadowClean level, const QString& chroma, const QString& out_format) {
    const QString work = QStringLiteral("yuv%1p16le").arg(chroma);
    const QString spp = clean_filter(qp);
    if (level == ShadowClean::Off)
        return QStringLiteral("[0:v]%1format=%2[out]").arg(spp.isEmpty() ? QString() : spp + QLatin1Char(','), out_format);
    struct P {
        double sigma_s, sigma_r, thr, a, b;
        const char* ata;
        int shadow_qp;
    };
    // Tuned 4 Dec 2026 (the doc above): light for a mild codec, standard for web H.264, strong for a starved HEVC.
    static const P params[4] = {
        {0, 0, 0, 0, 0, nullptr, 0},
        {4, 0.015, 1.0, 0.10, 0.30, nullptr, 0},
        {6, 0.020, 1.5, 0.15, 0.40, "atadenoise=0a=0.006:0b=0.012:1a=0.006:1b=0.012:2a=0.006:2b=0.012:s=5", 4},
        {8, 0.030, 2.5, 0.20, 0.50, "atadenoise=0a=0.008:0b=0.016:1a=0.008:1b=0.016:2a=0.008:2b=0.016:s=7", 4},
    };
    const P& p = params[int(level)];
    // The mask: the source's luma (limited range, 16-bit) to a weight, 1 at or under a, smoothstep to 0 at b, blurred.
    const QString n = QStringLiteral("((val/65535*255-16)/219)");
    const QString t = QStringLiteral("clip((%1-%2)/(%1-%3),0,1)").arg(p.b).arg(n).arg(p.a);
    const QString weight = QStringLiteral("%1*%1*(3-2*%1)*65535").arg(t);
    QString pre = spp.isEmpty() ? QString() : spp + QLatin1Char(',');
    QString shadow;
    if (p.shadow_qp > qp) shadow += clean_filter(p.shadow_qp) + QStringLiteral(",format=%1,").arg(work);
    if (p.ata) shadow += QString::fromLatin1(p.ata) + QLatin1Char(',');
    const QString cs = chroma == QLatin1String("420")   ? QStringLiteral("scale=iw/2:ih/2")
                       : chroma == QLatin1String("422") ? QStringLiteral("scale=iw/2:ih")
                                                        : QStringLiteral("null");
    return QStringLiteral(
               "[0:v]%1format=%2,split=3[o][p][m];"
               "[p]%3split=2[p1][p2];[p1]bilateral=sigmaS=%4:sigmaR=%5:planes=7[sm];"
               "[sm][p2]limitdiff=threshold=%6:elasticity=2:planes=7[pp];"
               "[m]extractplanes=y,lut=c0='%7',gblur=sigma=4,split=3[my][mu0][mv0];"
               "[mu0]%8[mu];[mv0]%8[mv];[my][mu][mv]mergeplanes=0x001020:%2[mask];"
               "[o][pp][mask]maskedmerge,format=%9[out]")
        .arg(pre, work, shadow)
        .arg(p.sigma_s)
        .arg(p.sigma_r)
        .arg(p.thr / 255.0, 0, 'f', 6)
        .arg(weight, cs, out_format);
}

QStringList clean_movie_arguments(const QString& source, const QString& out, int qp, ShadowClean level, const QString& pix_fmt) {
    // FFV1 (lossless) keeps the cleaned pictures exactly; the source's pixel format, colour tags and rate pass
    // through, the audio is copied, the metadata (timecode) kept.
    if (level == ShadowClean::Off)
        return {"-hide_banner", "-v", "error", "-nostdin", "-y", "-i", source, "-map", "0:v:0", "-map", "0:a?",
                "-vf", clean_filter(qp), "-c:v", "ffv1", "-level", "3", "-slices", "16", "-slicecrc", "1",
                "-c:a", "copy", "-map_metadata", "0", "-progress", "pipe:1", "-nostats", out};
    // 1.5: with the shadow clean, 10 bits in the source's own subsampling (as fine as 16 for a lifted gradient, half
    // the size).
    const QString chroma = chroma_of(pix_fmt);
    return {"-hide_banner", "-v", "error", "-nostdin", "-y", "-i", source, "-filter_complex",
            clean_graph(qp, level, chroma, QStringLiteral("yuv%1p10le").arg(chroma)), "-map", "[out]", "-map", "0:a?",
            "-c:v", "ffv1", "-level", "3", "-slices", "16", "-slicecrc", "1", "-c:a", "copy", "-map_metadata", "0",
            "-progress", "pipe:1", "-nostats", out};
}

QStringList clean_still_arguments(const QString& source, const QString& out, int qp, bool deep, ShadowClean level) {
    // deep (30 Nov 2026): a 16-bit PNG or TIFF stays a 16-bit file, though spp itself cleans at 10 bits at most (fine
    // steps below that are rounded to it); a JPEG has 8 bits to keep.
    if (level == ShadowClean::Off)
        return {"-hide_banner", "-v", "error", "-nostdin", "-y", "-i", source, "-frames:v", "1",
                "-vf", clean_filter(qp) + (deep ? QStringLiteral(",format=rgb48be") : QStringLiteral(",format=rgb24")), out};
    // 1.5: a 16-bit PNG, whatever came in: the smoothed shadows keep their in-between steps.
    return {"-hide_banner", "-v", "error", "-nostdin", "-y", "-i", source, "-frames:v", "1", "-filter_complex",
            clean_graph(qp, level, QStringLiteral("444"), QStringLiteral("rgb48be")), "-map", "[out]", out};
}

// ---- 5 Dec 2026: the motion clean -----------------------------------------------------------------------------------

bool motion_clean_applies(const QString& codec, const QString& pix_fmt) {
    const QString c = codec.toLower(), p = pix_fmt.toLower();
    const bool mezzanine = c.contains("prores") || c.contains("dnxh") || c == "ffv1" || c == "png" || c == "rawvideo" ||
                           c == "cfhd" || c == "v210" || c == "qtrle" || c == "utvideo" || c == "huffyuv" || c.isEmpty();
    const bool yuv = p.startsWith(QStringLiteral("yuv")) || p.startsWith(QStringLiteral("yuvj")) || p.startsWith(QStringLiteral("nv12")) ||
                     p.startsWith(QStringLiteral("p010"));
    const bool deep = p.contains(QStringLiteral("12")) || p.contains(QStringLiteral("16")) || p.contains(QStringLiteral("444"));
    return !mezzanine && yuv && !deep;
}

float motion_clean_sigma(ShadowClean) {
    // 5 Dec 2026 (the doc): 3 and 4 codes measured the same on web H.264 and HEVC; one tolerance for every strength until
    // a source shows otherwise.
    return 3.0f;
}

QStringList clean_decode_arguments(const QString& source, int qp, const QString& chroma) {
    const QString raw = QStringLiteral("yuv%1p16le").arg(chroma);
    const QString spp = clean_filter(qp);
    return {"-hide_banner", "-v", "error", "-nostdin", "-i", source, "-map", "0:v:0", "-vf",
            (spp.isEmpty() ? QString() : spp + QLatin1Char(',')) + QStringLiteral("format=") + raw, "-vsync", "0",
            "-f", "rawvideo", "-pix_fmt", raw, "-"};
}

QStringList clean_encode_arguments(const QString& source, const QString& out, int width, int height, const QString& rate,
                                   ShadowClean level, const QString& chroma, const QStringList& colour) {
    QStringList a{"-hide_banner", "-v", "error", "-nostdin", "-y", "-f", "rawvideo", "-pix_fmt", QStringLiteral("yuv%1p16le").arg(chroma),
                  "-s", QStringLiteral("%1x%2").arg(width).arg(height), "-r", rate.isEmpty() ? QStringLiteral("24") : rate,
                  "-i", "-", "-i", source, "-filter_complex", clean_graph(0, level, chroma, QStringLiteral("yuv%1p10le").arg(chroma)),
                  "-map", "[out]", "-map", "1:a?", "-c:v", "ffv1", "-level", "3", "-slices", "16", "-slicecrc", "1",
                  "-c:a", "copy", "-map_metadata", "1"};
    a << colour << out;
    return a;
}

namespace {
std::vector<std::string> std_args(const QString& exe, const QStringList& args) {
    std::vector<std::string> v{exe.toStdString()};
    for (const auto& x : args) v.push_back(x.toStdString());
    return v;
}
QString log_tail(const QString& file) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QByteArray all = f.readAll();
    return QString::fromUtf8(all.right(2000)).trimmed();
}
}  // namespace

QString run_motion_clean(const QString& ffmpeg, const QStringList& decode, const QStringList& encode, int width, int height,
                         const QString& chroma, float sigma, const QString& log_dir, const std::function<bool(int)>& progress) {
    if (width < 16 || height < 16) return QStringLiteral("the movie's size is not known");
    const int sx = chroma == QLatin1String("444") ? 1 : 2, sy = chroma == QLatin1String("420") ? 2 : 1;
    const int cw = (width + sx - 1) / sx, ch = (height + sy - 1) / sy;
    const std::size_t ny = std::size_t(width) * height, nc = std::size_t(cw) * ch, one = ny + 2 * nc;
    const QString dec_log = QDir(log_dir).filePath(QStringLiteral("motion_decode.log"));
    const QString enc_log = QDir(log_dir).filePath(QStringLiteral("motion_encode.log"));
    auto dec = Process::start(std_args(ffmpeg, decode), to_path(dec_log));
    if (!dec) return QStringLiteral("ffmpeg (decode) did not start: %1").arg(QString::fromStdString(dec.error().message));
    auto enc = Process::start_writer(std_args(ffmpeg, encode), to_path(enc_log));
    if (!enc) {
        (*dec)->kill();
        (*dec)->wait();
        return QStringLiteral("ffmpeg (encode) did not start: %1").arg(QString::fromStdString(enc.error().message));
    }
    MotionCleanOptions o;
    o.radius = kMotionCleanRadius;
    o.sigma = sigma;
    MotionClean mc(o);
    std::vector<std::uint16_t> in(one), out(one);
    int done = 0;
    bool broken = false, stopped = false;
    auto send = [&](const YuvFrame& f) {
        auto put = [](float v) { return std::uint16_t(std::clamp(int(std::lround(v * 256.f)), 0, 65535)); };
        for (std::size_t i = 0; i < ny; ++i) out[i] = put(f.y[i]);
        for (std::size_t i = 0; i < nc; ++i) out[ny + i] = put(f.u[i]), out[ny + nc + i] = put(f.v[i]);
        if (!(*enc)->write({reinterpret_cast<const std::uint8_t*>(out.data()), one * 2})) broken = true;
        ++done;
        if (progress && !progress(done)) stopped = true;
    };
    for (;;) {
        if (broken || stopped) break;
        const std::size_t got = (*dec)->read({reinterpret_cast<std::uint8_t*>(in.data()), one * 2});
        if (got < one * 2) break;
        YuvFrame f;
        f.width = width, f.height = height, f.cw = cw, f.ch = ch;
        f.y.resize(ny), f.u.resize(nc), f.v.resize(nc);
        for (std::size_t i = 0; i < ny; ++i) f.y[i] = float(in[i]) / 256.f;
        for (std::size_t i = 0; i < nc; ++i) f.u[i] = float(in[ny + i]) / 256.f, f.v[i] = float(in[ny + nc + i]) / 256.f;
        mc.push(std::move(f));
        while (mc.ready() && !broken && !stopped) send(mc.pop());
    }
    if (!broken && !stopped) {
        mc.finish();
        while (mc.ready() && !broken && !stopped) send(mc.pop());
    }
    if (stopped || broken) (*dec)->kill();
    (*enc)->close_input();
    const int ec = (*enc)->wait(), dc = (*dec)->wait();
    if (stopped) return QStringLiteral("stopped");
    if (dc != 0) return QStringLiteral("ffmpeg (decode) failed: %1").arg(log_tail(dec_log));
    if (broken || ec != 0) return QStringLiteral("ffmpeg (encode) failed: %1").arg(log_tail(enc_log));
    if (done == 0) return QStringLiteral("no frames came out of the decode: %1").arg(log_tail(dec_log));
    return {};
}

QString clean_cache_dir(const QString& source, int qp, ShadowClean level, bool motion) {
    const QFileInfo fi(source);
    const QByteArray key = (fi.absoluteFilePath() + "|" + QString::number(fi.size()) + "|" +
                            QString::number(fi.lastModified().toMSecsSinceEpoch()) + "|" + clean_filter(qp) +
                            (level == ShadowClean::Off ? QString() : QStringLiteral("|shadows:") + shadow_clean_id(level)) +
                            (motion ? QStringLiteral("|motion:%1").arg(kMotionCleanRadius) : QString()))
                               .toUtf8();
    const QString root = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    return QDir(root).filePath(QStringLiteral("clean/") +
                               QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex().left(16)));
}

QString clean_sidecar_path(const QString& copy) {
    const QFileInfo fi(copy);
    return fi.isDir() ? QDir(copy).filePath(QStringLiteral("rudra_clean.json")) : copy + QStringLiteral(".rudra_clean.json");
}

std::optional<CleanSidecar> read_clean_sidecar(const QString& copy) {
    if (copy.isEmpty()) return std::nullopt;
    QFile f(clean_sidecar_path(copy));
    if (!f.open(QIODevice::ReadOnly)) return std::nullopt;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o.value("schema").toString() != QLatin1String("rudra_clean_compression_v1")) return std::nullopt;
    CleanSidecar s;
    s.original = o.value("original").toString();
    s.filter = o.value("filter").toString();
    s.qp = o.value("qp").toInt();
    s.grid_before = o.value("block_grid_before").toDouble(1.0);
    s.grid_after = o.value("block_grid_after").toDouble(1.0);
    s.original_lossy = o.value("original_lossy").toBool(true);
    s.frames = o.value("frames").toInt();
    s.made = o.value("made").toString();
    s.shadows = parse_shadow_clean(o.value("shadow_clean").toString()).value_or(ShadowClean::Off);
    s.shadows_why = o.value("shadow_clean_why").toString();
    s.shadow_grid_before = o.value("shadow_grid_before").toDouble(1.0);
    s.motion_radius = o.value("motion_clean_radius").toInt(0);
    s.motion_sigma = o.value("motion_clean_sigma").toDouble(0.0);
    return s;
}

bool write_clean_sidecar(const QString& copy, const CleanSidecar& s) {
    QFile f(clean_sidecar_path(copy));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    const QJsonObject o{{"schema", "rudra_clean_compression_v1"}, {"original", s.original}, {"filter", s.filter},
                        {"qp", s.qp}, {"block_grid_before", s.grid_before}, {"block_grid_after", s.grid_after},
                        {"original_lossy", s.original_lossy}, {"frames", s.frames}, {"made", s.made},
                        {"shadow_clean", shadow_clean_id(s.shadows)}, {"shadow_clean_why", s.shadows_why},
                        {"shadow_grid_before", s.shadow_grid_before},
                        {"motion_clean_radius", s.motion_radius}, {"motion_clean_sigma", s.motion_sigma},
                        {"why", "Reconstruct > Clean compression: the codec's block grid cleaned with ffmpeg's spp at the "
                                "smallest strength that took it to a clean frame's (RUDRA 1.3); 1.5: the shadows cleaned for a "
                                "raised exposure (limited edge-aware smoothing, 10/16-bit copy); 5 Dec 2026: a lossy movie "
                                "averaged in time first, each frame with its neighbours moved onto it (motion clean)"}};
    return f.write(QJsonDocument(o).toJson()) > 0;
}

// ---- the action -------------------------------------------------------------------------------------------

namespace {
// The shot's own file or folder: a movie, a single still, or the folder of a sequence of stills.
QString shot_source(const std::optional<FrameSequence>& video, const std::vector<std::filesystem::path>& frames) {
    if (video) return from_path(video->path);
    if (frames.empty()) return {};
    if (frames.size() == 1) return from_path(frames.front());
    return from_path(frames.front().parent_path());
}
}  // namespace

std::optional<CleanSidecar> MainWindow::shot_clean_sidecar() const {
    return read_clean_sidecar(shot_source(shot_video_, frames_));
}

namespace {
QString same_path(const QString& p) { return p.isEmpty() ? p : QFileInfo(p).absoluteFilePath(); }
}  // namespace

void MainWindow::compression_status(const QString& text, const QString& state, const QString& button) {
    compression_status_shot_ = frames_.empty() ? QString() : same_path(shot_source(shot_video_, frames_));
    if (source_panel_) source_panel_->set_compression_status(text, state, button);
}

void MainWindow::sync_compression_status() {
    if (!source_panel_) return;
    source_panel_->set_compression_busy(cleaning_ || clean_measuring_, cleaning_);   // 5 Dec 2026: Stop while cleaning
    if (cleaning_) return;   // the running clean writes its own line
    const QString shot = frames_.empty() ? QString() : same_path(shot_source(shot_video_, frames_));
    if (shot == compression_status_shot_) return;   // still the shot the line speaks of
    compression_status_shot_ = shot;
    if (const auto side = shot.isEmpty() ? std::nullopt : read_clean_sidecar(shot)) {   // a cleaned copy says so
        source_panel_->set_compression_status(
            QStringLiteral("Cleaned: block grid %1 \u2192 %2 (a clean picture is 1.00)%3. The shot is now a lossless cleaned "
                           "copy; the original file is untouched")
                .arg(side->grid_before, 0, 'f', 2).arg(side->grid_after, 0, 'f', 2)
                .arg(side->shadows == ShadowClean::Off ? QString()
                                                       : QStringLiteral(", shadows cleaned (%1, for a raised exposure)")
                                                             .arg(shadow_clean_id(side->shadows))),
            QStringLiteral("ok"), QStringLiteral("Use the original"));
        return;
    }
    source_panel_->set_compression_status({}, {}, QStringLiteral("Check compression"));   // a new shot: not checked
}

namespace {
bool g_auto_clean = true;
}  // namespace

void set_auto_clean_for_tests(bool on) { g_auto_clean = on; }
bool auto_clean_compression_enabled() { return g_auto_clean; }

void MainWindow::maybe_auto_clean_compression() {
    if (!g_auto_clean || cleaning_ || clean_measuring_ || frames_.empty() || !session_.grade.clean_skies || use_model_ ||
        session_.grade.headroom_policy != HeadroomPolicy::Disabled || play_state_->playing.load())
        return;   // not while playing: the check holds the window for a few seconds
    const QString shot = same_path(shot_source(shot_video_, frames_));
    if (shot.isEmpty() || auto_clean_checked_.contains(shot)) return;
    if (read_clean_sidecar(shot) || !source_is_lossy()) {   // a cleaned copy already, or nothing a codec blocked
        auto_clean_checked_.push_back(shot);
        return;
    }
    int w = 0, h = 0;   // clean_compression needs the size: wait for a frame
    if (shot_video_ && shot_video_->stream) w = shot_video_->stream->width, h = shot_video_->stream->height;
    if (const SdrImage* s = frame_sdr(); s && (w <= 0 || h <= 0)) w = s->width(), h = s->height();
    if (w < 16 || h < 16) return;
    auto_clean_checked_.push_back(shot);
    QPointer<MainWindow> self(this);
    QTimer::singleShot(0, this, [self, shot] {
        if (!self || self->cleaning_ || self->clean_measuring_ || self->frames_.empty() || same_path(shot_source(self->shot_video_, self->frames_)) != shot)
            return;
        self->log(QStringLiteral("Clean skies: checking %1 for compression artifacts (Reconstruct > Clean skies)")
                      .arg(QDir::toNativeSeparators(shot)));
        self->clean_compression();
    });
}

namespace {
// The frame on screen as 8-bit RGB, its display codes as they are.
QImage frame_codes(const SdrImage& sdr) {
    const auto& b = sdr.buffer();
    if (b.width() <= 0 || b.height() <= 0) return {};
    QImage img(b.width(), b.height(), QImage::Format_RGB888);
    for (int y = 0; y < b.height(); ++y) {
        uchar* row = img.scanLine(y);
        for (int x = 0; x < b.width(); ++x)
            for (int c = 0; c < 3; ++c) row[x * 3 + c] = uchar(std::clamp(int(std::lround(b.at(c, y, x) * 255.0f)), 0, 255));
    }
    return img;
}
}  // namespace

namespace {
// A frame of the shot as the file has it, at its own size (8-bit codes): the codec's 8 x 8 grid lines up with the
// check's blocks only at the file's own size, not in the viewer's fitted preview.
QImage file_frame_codes(const std::filesystem::path& frame, ExrInput exr) {
#ifdef RUDRA_HAVE_STILL_DECODE
    if (auto file = ensure_frame_file(frame))
        if (auto d = decode_sdr_file(*file, exr)) return frame_codes(d->rgb);
#else
    (void)frame, (void)exr;
#endif
    return {};
}
// The same frame of a cleaned copy's original (a movie, a still or a folder of frames).
QImage original_frame_codes(const QString& original, int index, ExrInput exr) {
    auto seq = open_sequence(original.toStdString());
    if (!seq || seq->frames.empty()) {
        QImage img(original);   // a single still
        return img.isNull() ? QImage() : img.convertToFormat(QImage::Format_RGB888);
    }
    const int i = std::clamp(index, 0, seq->count() - 1);
    auto file = sequence_frame_file(*seq, i);
    return file ? file_frame_codes(*file, exr) : QImage();
}
}  // namespace

void MainWindow::check_compression_visual() {
    // 1.5 final (4 Dec 2026, Ahmed: "the compression scanner does not work"): the check always shows. It used to go
    // straight to the clean (or back to the original) whenever a clean was running, which Clean skies starts by itself
    // when a compressed shot opens, or when the cleaned copy was the shot, so the check was seldom seen.
    if (!pixel_scan_ || frames_.empty() || !QSettings().value(QStringLiteral("pixelScan/show"), true).toBool()) {
        clean_compression();
        return;
    }
    // 1.5 final (board A, approved 4 Dec 2026: "scan compression visualization should work like a realtime
    // visualizer"): a shot of more than one frame is checked live, every frame as it plays (live_scan.hpp); the single
    // frame check stays for a still and for Inspect this frame. pixelScan/live false brings back the one-frame check.
    if (live_scan_ && frames_.size() > 1 && QSettings().value(QStringLiteral("pixelScan/live"), true).toBool()) {
        if (!(shot_clean_sidecar() && !cleaning_ && !clean_measuring_ && open_live_scan_compare())) open_live_scan();
        return;
    }
    QImage img = current_ >= 0 && current_ < int(frames_.size()) ? file_frame_codes(frames_[std::size_t(current_)], exr_input_) : QImage();
    if (img.isNull())
        if (const SdrImage* s = frame_sdr()) img = frame_codes(*s);
    if (img.width() < 16 || img.height() < 16) {
        clean_compression();
        return;
    }
    if (viewer_stack_->currentWidget() != pixel_scan_) pixel_scan_back_ = viewer_stack_->currentIndex();
    if (dead_view_ && dead_view_->active()) dead_view_->stop();
    const auto side = shot_clean_sidecar();
    const QString name = QFileInfo(side ? side->original : shot_source(shot_video_, frames_)).fileName();
    const QString title = QStringLiteral("%1, frame %2").arg(name).arg(current_ + 1);
    if (side) {   // the cleaned copy is the shot: the original's same frame beside it
        const QImage before = original_frame_codes(side->original, current_, exr_input_);
        if (!before.isNull() && before.size() == img.size()) {
            QString level = side->shadows == ShadowClean::Off ? QStringLiteral("block grid only") : shadow_clean_id(side->shadows);
            if (!level.isEmpty()) level[0] = level[0].toUpper();
            if (side->motion_radius > 0) level += QStringLiteral(" + motion clean");
            pixel_scan_->show_compare(before, img, title, level);
            viewer_stack_->setCurrentWidget(pixel_scan_);
            log(QStringLiteral("Check compression: frame %1 of the original and of the cleaned copy (%2): blocky shadow "
                               "blocks %3% -> %4%")
                    .arg(current_ + 1).arg(level).arg(pixel_scan_->before_share() * 100, 0, 'f', 0)
                    .arg(pixel_scan_->after_share() * 100, 0, 'f', 0));
            return;
        }
    }
    // 1.5 final (design audit, 4 Dec 2026): the result at once, no scan line (pixelScan/seconds > 0 brings the scan back).
    pixel_scan_->start(img, title, QSettings().value(QStringLiteral("pixelScan/seconds"), 0.0).toDouble());
    if (cleaning_ || clean_measuring_) {   // a clean is running (Clean skies starts one on open): Before | After when done
        pixel_scan_->set_cleaning(true);
        clean_before_frame_ = img;
        clean_before_index_ = current_;
        clean_compare_pending_ = true;
    }
    viewer_stack_->setCurrentWidget(pixel_scan_);
    log(QStringLiteral("Check compression: the pixel check on frame %1 (%2 shadow blocks, %3 blocky)")
            .arg(current_ + 1).arg(pixel_scan_->result().clean + pixel_scan_->result().blocky).arg(pixel_scan_->result().blocky));
}

void MainWindow::maybe_show_clean_compare() {
    // 1.5 final (board A): a clean asked from the live check plays again, Before | After, once the copy is the shot.
    if (live_compare_pending_ && live_scan_ && !cleaning_ && !clean_measuring_ && frame_sdr() && shot_clean_sidecar()) {
        live_compare_pending_ = false;
        open_live_scan_compare();
    }
    if (!clean_compare_pending_ || !pixel_scan_ || cleaning_) return;
    const auto side = shot_clean_sidecar();
    const SdrImage* s = frame_sdr();
    if (!side || !s || frames_.empty()) return;   // the cleaned copy is not the shot yet
    if (clean_before_index_ >= 0 && clean_before_index_ < int(frames_.size()) && current_ != clean_before_index_) {
        step_to(clean_before_index_);   // the same frame as before the clean; called again when it lands
        return;
    }
    clean_compare_pending_ = false;
    QImage after = file_frame_codes(frames_[std::size_t(std::clamp(current_, 0, int(frames_.size()) - 1))], exr_input_);
    if (after.isNull()) after = frame_codes(*s);
    if (after.size() != clean_before_frame_.size()) return;
    QString level = side->shadows == ShadowClean::Off ? QStringLiteral("block grid only") : shadow_clean_id(side->shadows);
    if (!level.isEmpty()) level[0] = level[0].toUpper();
    if (side->motion_radius > 0) level += QStringLiteral(" + motion clean");
    if (viewer_stack_->currentWidget() != pixel_scan_) pixel_scan_back_ = viewer_stack_->currentIndex();
    pixel_scan_->show_compare(clean_before_frame_, after,
                              QStringLiteral("%1, frame %2").arg(QFileInfo(side->original).fileName()).arg(current_ + 1), level);
    viewer_stack_->setCurrentWidget(pixel_scan_);
    log(QStringLiteral("Check compression: frame %1 before and after the clean (%2): blocky shadow blocks %3% -> %4%")
            .arg(current_ + 1).arg(level).arg(pixel_scan_->before_share() * 100, 0, 'f', 0)
            .arg(pixel_scan_->after_share() * 100, 0, 'f', 0));
}

namespace {
// What the live check reads for a shot: a movie through the app's decoder, frames one by one otherwise.
LiveSource live_source_of(const std::optional<FrameSequence>& video, const std::vector<std::filesystem::path>& frames,
                          double fps, ExrInput exr) {
    LiveSource s;
    s.frames = int(frames.size());
    s.fps = fps;
    s.timecode = std::max(1, int(std::lround(fps))) * 3600;   // the page's timecode: from 01:00:00:00
    if (video) {
        s.movie = video->path;
        if (video->stream) {
            s.width = video->stream->width, s.height = video->stream->height;
            s.bits = std::max(8, planar_luma_bits(video->stream->pix_fmt));
        }
        return s;
    }
    s.read = [frames, exr](int i) { return i >= 0 && i < int(frames.size()) ? file_frame_codes(frames[std::size_t(i)], exr) : QImage(); };
    return s;
}
}  // namespace

namespace {
// The viewer's own rows (its status strip above, its pill below) say nothing about the live check: hidden while it
// shows, so the page has the height the board gives it; back as they were when it closes.
void live_surround(QWidget* w, bool hide) {
    // 1.5 final (A8 in the app, 5 Dec 2026): Compression QC is a focus mode, as Photos' Edit and Final Cut's full-screen
    // viewer are. The library and the inspector step aside and the transport goes (the page has its own timecode and its
    // own lane), so the page gets the room the board was drawn for; all of it comes back as it was on the way out.
    std::vector<QWidget*> rows;
    for (const char* name : {"viewerTools", "viewerPillRow", "transport"})
        if (auto* r = w->findChild<QWidget*>(QString::fromLatin1(name))) rows.push_back(r);
    for (const char* name : {"railLeft", "railRight", "scopesDock"}) {
        QWidget* r = w->findChild<QWidget*>(QString::fromLatin1(name));
        while (r && r->parentWidget() && r->parentWidget()->objectName() != QLatin1String("body")) r = r->parentWidget();
        if (r && r->parentWidget()) rows.push_back(r);
    }
    for (QWidget* r : rows) {
        if (hide && r->isVisible()) {
            r->setProperty("liveHidden", true);
            r->hide();
        } else if (!hide && r->property("liveHidden").toBool()) {
            r->setProperty("liveHidden", false);
            r->show();
        }
    }
}
}  // namespace

void MainWindow::open_live_scan() {
    if (!live_scan_ || frames_.empty()) return;
    if (viewer_stack_->currentWidget() != live_scan_ && viewer_stack_->currentWidget() != pixel_scan_)
        pixel_scan_back_ = viewer_stack_->currentIndex();
    if (dead_view_ && dead_view_->active()) dead_view_->stop();
    if (pixel_scan_ && pixel_scan_->active()) pixel_scan_->stop();
    if (playing()) stop_playback();   // the check reads the shot itself; the viewer stands still
    const QString name = QFileInfo(shot_source(shot_video_, frames_)).fileName();
    live_surround(this, true);
    live_scan_->start(live_source_of(shot_video_, frames_, play_fps(), exr_input_), name);
    if (cleaning_ || clean_measuring_) {   // a clean is running (Clean skies starts one on open): Before | After when done
        live_scan_->set_cleaning(true);
        live_compare_pending_ = true;
    }
    viewer_stack_->setCurrentWidget(live_scan_);
    log(QStringLiteral("Check compression: live, every %1 frame(s) of %2 (%3)").arg(live_scan_->step()).arg(frames_.size()).arg(name));
}

bool MainWindow::open_live_scan_compare() {
    const auto side = shot_clean_sidecar();
    if (!live_scan_ || !side || frames_.empty()) return false;
    LiveSource after = live_source_of(shot_video_, frames_, play_fps(), exr_input_);
    LiveSource before;
    before.frames = int(frames_.size());
    before.fps = play_fps();
    const QString original = side->original;
    if (QFileInfo(original).isFile() && shot_video_) {
        before.movie = to_path(original);
        before.width = after.width, before.height = after.height;   // a clean keeps the frame's size
        before.bits = 0;                                              // the original's depth: ffprobe asks
        before.width = 0;
    } else {   // a folder of frames, or a still: its frames by number, the same frame numbers as the copy's
        auto seq = open_sequence(original.toStdString());
        if (!seq || seq->frames.empty()) return false;
        auto shared = std::make_shared<FrameSequence>(std::move(*seq));
        const ExrInput exr = exr_input_;
        before.frames = std::min(before.frames, shared->count());
        before.read = [shared, exr](int i) {
            auto file = sequence_frame_file(*shared, std::clamp(i, 0, shared->count() - 1));
            return file ? file_frame_codes(*file, exr) : QImage();
        };
    }
    std::error_code ec;
    if (!before.movie.empty() && !std::filesystem::exists(before.movie, ec)) return false;
    if (viewer_stack_->currentWidget() != live_scan_ && viewer_stack_->currentWidget() != pixel_scan_)
        pixel_scan_back_ = viewer_stack_->currentIndex();
    if (pixel_scan_ && pixel_scan_->active()) pixel_scan_->stop();
    if (dead_view_ && dead_view_->active()) dead_view_->stop();
    if (playing()) stop_playback();
    QString level = side->shadows == ShadowClean::Off ? QStringLiteral("block grid only") : shadow_clean_id(side->shadows);
    if (!level.isEmpty()) level[0] = level[0].toUpper();
    if (side->motion_radius > 0) level += QStringLiteral(" + motion clean");
    live_surround(this, true);
    live_scan_->start_compare(before, after, QFileInfo(original).fileName(), level);
    viewer_stack_->setCurrentWidget(live_scan_);
    log(QStringLiteral("Check compression: live Before | After of %1 and its cleaned copy (%2)").arg(QFileInfo(original).fileName(), level));
    return true;
}

void MainWindow::close_live_scan() {
    if (!live_scan_) return;
    if (live_scan_->active()) live_scan_->stop();
    live_surround(this, false);
    if (viewer_stack_->currentWidget() == live_scan_)
        viewer_stack_->setCurrentIndex(std::clamp(pixel_scan_back_, 0, viewer_stack_->count() - 1));
    if (viewer_stack_->currentWidget() == live_scan_ || viewer_stack_->currentWidget() == pixel_scan_)
        viewer_stack_->setCurrentIndex(0);
}

void MainWindow::close_pixel_scan() {
    if (!pixel_scan_) return;
    if (pixel_scan_->active()) pixel_scan_->stop();
    if (viewer_stack_->currentWidget() == pixel_scan_)
        viewer_stack_->setCurrentIndex(std::clamp(pixel_scan_back_, 0, viewer_stack_->count() - 1));
    if (viewer_stack_->currentWidget() == pixel_scan_) viewer_stack_->setCurrentIndex(0);
}

namespace {
// The motion clean's job (5 Dec 2026): its marker in the job list, and what it runs.
constexpr const char* kMotionJob = "<rudra-motion-clean>";
struct MotionJob {
    QStringList decode, encode, fallback;
    int w = 0, h = 0;
    QString chroma, log_dir;
    float sigma = 3.0f;
};
}  // namespace

void MainWindow::clean_compression() {
    if (frames_.empty()) {
        statusBar()->showMessage(QStringLiteral("Clean compression: open a shot first"), 5000);
        return;
    }
    if (cleaning_) {
        statusBar()->showMessage(QStringLiteral("Clean compression: already cleaning this shot"), 5000);
        return;
    }
    if (clean_measuring_) {
        statusBar()->showMessage(QStringLiteral("Clean compression: already measuring this shot"), 5000);
        return;
    }
    if (const auto side = shot_clean_sidecar()) {   // a cleaned copy on screen: back to the original
        if (!QFileInfo::exists(side->original)) {
            log(QStringLiteral("Clean compression: the original %1 is not there any more").arg(QDir::toNativeSeparators(side->original)));
            return;
        }
        log(QStringLiteral("Clean compression: back to the original %1").arg(QDir::toNativeSeparators(side->original)));
        const double before = side->grid_before;
        const QString original = side->original;
        open_media(original);
        // Said of the original, whenever its frames land (open_media may finish later).
        compression_status_shot_ = same_path(original);
        if (source_panel_)
            source_panel_->set_compression_status(
                QStringLiteral("The original: compression artifacts (block grid %1; a clean picture is 1.00). Check "
                               "compression uses the cleaned copy again").arg(before, 0, 'f', 2),
                QStringLiteral("warn"), QStringLiteral("Check compression"));
        return;
    }
    const QString source = shot_source(shot_video_, frames_);
    const bool movie = shot_video_.has_value();
    // 30 Nov 2026 (user report: a ProRes 4444 .mov "OK" with its blocks plain to see): the picture is measured,
    // whatever its codec. A ProRes, DNx or PNG made from an H.264 or a JPEG keeps the blocks it was given; the codec
    // only said how it was stored last. Float stills (EXR, float TIFF) are not cleaned: the copy is 8-bit PNG.
    const bool lossy = source_is_lossy();
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty()) {
        log(QStringLiteral("Clean compression: ffmpeg is not on the PATH"));
        compression_status(QStringLiteral("Not checked: ffmpeg is not on the PATH"), QStringLiteral("warn"));
        return;
    }
    // The stills to clean (a movie is one file) and the frames to measure.
    std::vector<QString> stills;
    if (!movie) {
        for (const auto& f : frames_)
            if (is_lossy_still_path(f.string())) stills.push_back(from_path(f));
        if (stills.empty() && !lossy)   // PNG, TIFF, BMP stills: measured too, EXR left out
            for (const auto& f : frames_)
                if (QFileInfo(from_path(f)).suffix().compare(QStringLiteral("exr"), Qt::CaseInsensitive) != 0)
                    stills.push_back(from_path(f));
        stills.erase(std::unique(stills.begin(), stills.end()), stills.end());   // a held (missing) frame once
#ifdef RUDRA_HAVE_STILL_DECODE
        // Float stills (a float TIFF) are not cleaned either: the cleaned copy is an integer PNG (PR review). A shot is
        // one format: its first still says.
        if (!stills.empty() && !lossy)
            if (auto d = decode_sdr_file(to_path(stills.front())); d && d->bits >= 32) stills.clear();
#endif
        if (stills.empty()) {
            compression_status(QStringLiteral("Not checked: float frames (EXR, float TIFF) are not cleaned"), QStringLiteral("ok"));
            return;
        }
    }
    int w = 0, h = 0;
    if (movie && shot_video_->stream) w = shot_video_->stream->width, h = shot_video_->stream->height;
    if (const SdrImage* s = frame_sdr(); s && (w <= 0 || h <= 0)) w = s->width(), h = s->height();
    if (w < 16 || h < 16) {
        log(QStringLiteral("Clean compression: the shot's size is not known yet (show a frame first)"));
        compression_status(QStringLiteral("Not checked yet: show a frame first"), QStringLiteral("warn"));
        return;
    }
    // 1.5 final (4 Dec 2026, Ahmed: "the app is slow"): the 5 frames are measured off the window's thread. This held
    // the window, with a wait cursor, for several seconds, and Clean skies starts it by itself on every compressed shot
    // that opens. The window stays live; when the numbers are in, the clean goes on from here.
    if (!(clean_measure_ && clean_measure_->source == source && clean_measure_->w == w && clean_measure_->h == h)) {
        if (clean_measuring_) {
            statusBar()->showMessage(QStringLiteral("Clean compression: already measuring this shot"), 5000);
            return;
        }
        clean_measuring_ = true;
        statusBar()->showMessage(QStringLiteral("Clean compression: measuring the block grid on %1 frames\u2026").arg(kCleanSamples));
        compression_status(QStringLiteral("Checking %1 frames for compression artifacts\u2026").arg(kCleanSamples), QStringLiteral("busy"));
        if (source_panel_) source_panel_->set_compression_busy(true);
        // What each sample reads: a movie at a time, a still by its file.
        std::vector<std::pair<QString, double>> samples;
        for (int k = 0; k < kCleanSamples; ++k) {
            if (movie) {
                const double fps = shot_video_->fps.value_or(24.0);
                const int count = std::max(1, int(frames_.size()));
                samples.emplace_back(source, (count * (0.1 + 0.2 * k)) / std::max(fps, 1.0));
            } else {
                if (stills.empty()) break;
                samples.emplace_back(stills[std::size_t(std::llround(double(k) * double(stills.size() - 1) / std::max(1, kCleanSamples - 1)))], -1.0);
                if (k > 0 && stills.size() == 1) break;
            }
        }
        QPointer<MainWindow> self(this);
        std::thread([self, samples = std::move(samples), ffmpeg, source, w, h] {
            CleanMeasure m;
            m.source = source, m.w = w, m.h = h;
            const int n = int(std::size(kCleanQps));
            m.sum.assign(std::size_t(n), 0.0);
            for (const auto& [src, seek] : samples) {
                QProcess p;
                p.start(ffmpeg, clean_probe_arguments(src, seek));
                if (!p.waitForFinished(120000) || p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
                    const QString err = QString::fromUtf8(p.readAllStandardError()).trimmed();
                    m.no_spp = m.no_spp || err.contains(QStringLiteral("No such filter: 'spp'"));
                    m.last_error = err.section('\n', -1);
                    continue;
                }
                const QByteArray raw = p.readAllStandardOutput();
                const auto grids = clean_stack_grids(raw, w, h, n);
                if (grids.size() != std::size_t(n)) continue;
                for (int i = 0; i < n; ++i) m.sum[std::size_t(i)] += grids[std::size_t(i)];
                m.shadow_sum += shadow_block_grid(reinterpret_cast<const std::uint8_t*>(raw.constData()), w, h, w);
                ++m.measured;
            }
            QMetaObject::invokeMethod(qApp, [self, m = std::move(m)]() mutable {
                if (!self) return;
                self->clean_measuring_ = false;
                if (self->source_panel_) self->source_panel_->set_compression_busy(false);
                const QString now = self->frames_.empty() ? QString() : shot_source(self->shot_video_, self->frames_);
                if (now != m.source) {   // another shot meanwhile: this one is not cleaned now
                    self->statusBar()->clearMessage();
                    return;
                }
                self->clean_measure_ = std::move(m);
                self->clean_compression();   // goes on with the numbers
            }, Qt::QueuedConnection);
        }).detach();
        return;
    }
    const CleanMeasure took = *clean_measure_;
    clean_measure_.reset();
    const int n = int(std::size(kCleanQps));
    std::vector<double> sum = took.sum;
    const double shadow_sum = took.shadow_sum;
    const int measured = took.measured;
    const QString last_error = took.last_error;
    const bool no_spp = took.no_spp;
    (void)n;
    if (!measured) {
        log(QStringLiteral("Clean compression: ffmpeg could not measure %1%2").arg(QDir::toNativeSeparators(source))
                .arg(last_error.isEmpty() ? QString() : QStringLiteral(": ") + last_error));
        statusBar()->clearMessage();
        // An ffmpeg built without the GPL filters (an LGPL build on the PATH instead of RUDRA's own) has no spp.
        compression_status(no_spp
                               ? QStringLiteral("Not checked: this ffmpeg has no spp filter (an LGPL build); RUDRA's own ffmpeg has it")
                               : QStringLiteral("Not checked: ffmpeg could not read the shot (see the log)"),
                           QStringLiteral("warn"));
        return;
    }
    std::vector<double> mean(sum.size());
    for (std::size_t i = 0; i < sum.size(); ++i) mean[i] = sum[i] / measured;
    const int qp = choose_cleanup_qp(kCleanQps, mean, kCleanTarget);
    const auto at = std::size_t(std::find(std::begin(kCleanQps), std::end(kCleanQps), qp) - std::begin(kCleanQps));
    // 1.5 (4 Dec 2026): the shadows, as a raised exposure shows them. Auto reads how hard the codec starved the picture
    // (bits per pixel, codec, bit depth) and the lifted shadows' block grid; Reconstruct's Shadow clean can say instead.
    const double shadow_grid = shadow_sum / measured;
    ShadowClean shadows = ShadowClean::Off;
    QString shadows_why;
    {
        const QString pick = QSettings().value(QStringLiteral("clean/shadows"), QStringLiteral("auto")).toString();
        QString codec, pix;
        double bpp = 0.0;
        int bits = 8;
        if (movie && shot_video_->stream) {
            codec = QString::fromStdString(shot_video_->stream->codec_name);
            pix = QString::fromStdString(shot_video_->stream->pix_fmt);
            bits = pix.contains(QStringLiteral("16")) ? 16 : pix.contains(QStringLiteral("12")) ? 12 : pix.contains(QStringLiteral("10")) ? 10 : 8;
            const double px = double(w) * h * double(std::max<std::size_t>(frames_.size(), 1));
            bpp = px > 0 ? double(QFileInfo(source).size()) * 8.0 / px : 0.0;
        }
        if (const auto forced = parse_shadow_clean(pick)) {
            shadows = *forced;
            shadows_why = QStringLiteral("set by hand (Reconstruct > Shadow clean)");
        } else {
            shadows = choose_shadow_clean(!movie, codec, bpp, bits, mean[0], shadow_grid);
            shadows_why = movie ? QStringLiteral("auto: %1 %2-bit at %3 bits per pixel, shadow block grid %4")
                                      .arg(codec.isEmpty() ? QStringLiteral("video") : codec).arg(bits)
                                      .arg(bpp, 0, 'f', 3).arg(shadow_grid, 0, 'f', 2)
                                : QStringLiteral("auto: block grid %1, shadow block grid %2")
                                      .arg(mean[0], 0, 'f', 2).arg(shadow_grid, 0, 'f', 2);
        }
        if (!lossy && !movie && shadows != ShadowClean::Off && pick == QLatin1String("auto") && mean[0] < 1.05)
            shadows = ShadowClean::Off;   // a lossless still with no blocks: nothing a codec left
    }
    if (qp == 0 && shadows == ShadowClean::Off) {
        const QString t = QStringLiteral("Clean compression: no block grid to clean in %1 (%2, a clean frame 1.00; cleaned "
                                         "from %3); the shadows lifted +3 stops are clean too (%4; %5)")
                              .arg(QFileInfo(source).fileName()).arg(mean[0], 0, 'f', 2).arg(kCleanTarget, 0, 'f', 2)
                              .arg(shadow_grid, 0, 'f', 2).arg(shadows_why);
        log(t);
        statusBar()->showMessage(t, 8000);
        compression_status(QStringLiteral("OK \u00b7 no compression artifacts (block grid %1, shadows %2; a clean picture is 1.00)")
                               .arg(mean[0], 0, 'f', 2).arg(shadow_grid, 0, 'f', 2), QStringLiteral("ok"));
        return;
    }
    // 5 Dec 2026: the motion clean, for a lossy movie with something to clean (clean/motion "off" turns it off).
    const QString pix = movie && shot_video_->stream ? QString::fromStdString(shot_video_->stream->pix_fmt) : QString();
    const QString codec_name = movie && shot_video_->stream ? QString::fromStdString(shot_video_->stream->codec_name) : QString();
    bool motion = movie && lossy && motion_clean_applies(codec_name, pix) &&
                  QSettings().value(QStringLiteral("clean/motion"), QStringLiteral("auto")).toString() != QLatin1String("off");
    if (motion) {   // frames as they are stored, square pixels, progressive: what the raw pipe between the ffmpegs keeps
        const auto& st = *shot_video_->stream;
        const QString sar = QString::fromStdString(st.sample_aspect_ratio), field = QString::fromStdString(st.field_order);
        motion = std::fabs(st.rotation) < 0.5 && (sar.isEmpty() || sar == "1:1" || sar == "0:1" || sar == "N/A") &&
                 (field.isEmpty() || field == "progressive" || field == "unknown");
    }
    // With the motion clean first, Auto takes the shadow clean one level down: the motion clean already brings the lifted
    // shadows' block grid as low (02V 0.98, the shadow clean alone 0.98), and the shadow clean's smoothing is what moves a
    // web encode away from its master (-0.27 dB at +0 on average). A level picked by hand stays as picked.
    if (motion && shadows != ShadowClean::Off &&
        !parse_shadow_clean(QSettings().value(QStringLiteral("clean/shadows"), QStringLiteral("auto")).toString())) {
        shadows = ShadowClean(int(shadows) - 1);
        shadows_why += QStringLiteral("; one level down, the motion clean runs first");
    }
    // The copy: a folder in the app's cache. The disk: FFV1 keeps about 60 % of the raw 4:2:0 picture.
    const QString dir = clean_cache_dir(source, qp, shadows, motion);
    QDir().mkpath(dir);
    const QString copy = movie ? QDir(dir).filePath(QFileInfo(source).completeBaseName() + QStringLiteral("_clean.mkv"))
                               : stills.size() == 1 ? QDir(dir).filePath(QFileInfo(stills.front()).completeBaseName() + ".png")
                                                    : dir;
    // 11 Dec 2026 (audit M9): a movie is written under a name of this run's own and renamed to the copy only when it is
    // whole. Stop then Clean again with the same settings started a second encoder on the copy's path while the
    // first could still be finishing it, and the stop's delayed remove (3 s later) could delete the new run's copy,
    // whose sidecar then said a copy existed. Parts a stopped run left behind (Windows keeps a file its writer still
    // holds) are cleared here; one still held stays until the next run.
    const QString part = movie ? QDir(dir).filePath(QFileInfo(source).completeBaseName() +
                                                    QStringLiteral("_clean.part-%1.mkv").arg(QDateTime::currentMSecsSinceEpoch()))
                               : copy;
    if (movie)
        for (const QString& old : QDir(dir).entryList({QFileInfo(source).completeBaseName() + QStringLiteral("_clean.part-*.mkv")}, QDir::Files))
            QFile::remove(QDir(dir).filePath(old));
    CleanSidecar side{QFileInfo(source).absoluteFilePath(), clean_filter(qp), qp, mean[0], mean[at], true,
                      movie ? int(frames_.size()) : int(stills.size()), QDateTime::currentDateTime().toString(Qt::ISODate)};
    side.shadows = shadows;
    side.shadows_why = shadows_why;
    side.shadow_grid_before = shadow_grid;
    if (motion) {
        side.motion_radius = kMotionCleanRadius;
        side.motion_sigma = motion_clean_sigma(shadows);
        side.filter = (side.filter.isEmpty() ? QString() : side.filter + QStringLiteral(" + ")) +
                      QStringLiteral("motion clean (%1 frames)").arg(2 * kMotionCleanRadius + 1);
    }
    if (shadows != ShadowClean::Off)
        side.filter = (side.filter.isEmpty() ? QString() : side.filter + QStringLiteral(" + ")) +
                      QStringLiteral("shadow clean (%1)").arg(shadow_clean_id(shadows));
    if (read_clean_sidecar(copy)) {   // made before for this file and strength
        log(QStringLiteral("Clean compression: the cleaned copy made earlier (%1)").arg(QDir::toNativeSeparators(copy)));
        open_media(copy);
        return;
    }
    const double need = movie ? double(w) * h * 1.5 * (shadows != ShadowClean::Off || motion ? 1.3 : 0.6) * double(std::max<std::size_t>(frames_.size(), 1))
                              : double(w) * h * 3.0 * 0.6 * double(stills.size());
    const QStorageInfo disk(dir);
    if (disk.isValid() && double(disk.bytesAvailable()) < need + 1e9) {
        log(QStringLiteral("Clean compression: about %1 GB is needed in %2 and %3 GB is free")
                .arg(need / 1e9, 0, 'f', 1).arg(QDir::toNativeSeparators(dir)).arg(double(disk.bytesAvailable()) / 1e9, 0, 'f', 1));
        compression_status(QStringLiteral("Compression artifacts found (block grid %1), but there is not enough disk space to "
                                          "clean them (see the log)").arg(mean[0], 0, 'f', 2), QStringLiteral("warn"));
        return;
    }
    log(QStringLiteral("Clean compression: %1, block grid %2 (a clean frame 1.00)%3; shadows lifted +3 stops: block grid %4, "
                       "shadow clean %5 (%6); a cleaned copy into %7")
            .arg(QFileInfo(source).fileName()).arg(mean[0], 0, 'f', 2)
            .arg(qp ? QStringLiteral(": %1 takes it to %2").arg(clean_filter(qp)).arg(mean[at], 0, 'f', 2) : QString())
            .arg(shadow_grid, 0, 'f', 2).arg(shadow_clean_id(shadows), shadows_why, QDir::toNativeSeparators(dir)));
    if (motion)
        log(QStringLiteral("Clean compression: the motion clean first: each frame averaged with %1 before and %1 after, moved "
                           "onto it, where they match (tolerance %2 codes)").arg(kMotionCleanRadius).arg(motion_clean_sigma(shadows), 0, 'f', 1));
    compression_status(QStringLiteral("Compression artifacts found (block grid %1, shadows %2): cleaning them\u2026")
                           .arg(mean[0], 0, 'f', 2).arg(shadow_grid, 0, 'f', 2),
                       QStringLiteral("busy"));
    cleaning_ = true;
    clean_stop_ = std::make_shared<std::atomic<bool>>(false);
    clean_copy_ = part;   // what a Stop removes: this run's own file, never a finished copy
    sync_checks();
    sync_compression_status();   // the Source card's row says Stop now
    // One ffmpeg after another: the movie, or each still.
    auto jobs = std::make_shared<std::vector<QStringList>>();
    auto plain = std::make_shared<std::vector<QStringList>>();   // 1.5: without the shadow clean, if this ffmpeg lacks its filters
    auto sidep = std::make_shared<CleanSidecar>(side);
    // The motion clean's two ffmpegs (its job in `jobs` is the marker kMotionJob); without it, if they fail, the clean
    // as before 5 Dec 2026.
    auto motion_job = std::make_shared<MotionJob>();
    if (movie) {
        if (motion) {
            const auto& st = *shot_video_->stream;
            QStringList colour;
            if (st.color_primaries) colour << "-color_primaries" << QString::fromStdString(*st.color_primaries);
            if (st.color_transfer) colour << "-color_trc" << QString::fromStdString(*st.color_transfer);
            if (st.color_space) colour << "-colorspace" << QString::fromStdString(*st.color_space);
            if (st.color_range) colour << "-color_range" << QString::fromStdString(*st.color_range);
            QString rate = QString::fromStdString(st.avg_frame_rate);
            if (rate.isEmpty() || rate.startsWith(QLatin1Char('0'))) rate = QString::number(shot_video_->fps.value_or(24.0), 'f', 6);
            const QString chroma = chroma_of(pix);
            motion_job->decode = clean_decode_arguments(source, qp, chroma);
            motion_job->encode = clean_encode_arguments(source, part, w, h, rate, shadows, chroma, colour);
            motion_job->w = w, motion_job->h = h, motion_job->chroma = chroma, motion_job->sigma = motion_clean_sigma(shadows);
            motion_job->log_dir = dir;
            motion_job->fallback = clean_movie_arguments(source, part, qp, shadows, pix);
            jobs->push_back(QStringList{QString::fromLatin1(kMotionJob)});
        } else {
            jobs->push_back(clean_movie_arguments(source, part, qp, shadows, pix));
        }
        plain->push_back(clean_movie_arguments(source, part, std::max(qp, 2), ShadowClean::Off));
    } else {
        for (const auto& s : stills) {
            const QString out = QDir(dir).filePath(QFileInfo(s).completeBaseName() + ".png");
            jobs->push_back(clean_still_arguments(s, out, qp, !is_lossy_still_path(s.toStdString()), shadows));
            plain->push_back(clean_still_arguments(s, out, std::max(qp, 2), !is_lossy_still_path(s.toStdString())));
        }
    }
    const int total = movie ? std::max(1, int(frames_.size())) : int(jobs->size());
    auto next = std::make_shared<std::function<void(int)>>();
    const std::weak_ptr<std::function<void(int)>> weak_next = next;
    QPointer<MainWindow> self(this);
    const auto stop = clean_stop_;
    *next = [self, ffmpeg, jobs, plain, weak_next, total, movie, copy, part, sidep, motion_job, stop](int i) {
        if (!self) return;
        if (stop->load()) return;   // stopped: stop_clean_compression has said so and tidied up
        if (i >= int(jobs->size())) {
            self->cleaning_ = false;
            if (movie && part != copy) {   // 11 Dec 2026 (audit M9): whole now, so it becomes the copy
                QFile::remove(copy);
                if (!QFile::rename(part, copy)) {
                    QFile::remove(part);
                    self->log(QStringLiteral("Clean compression: the cleaned copy could not be moved into place (%1)")
                                  .arg(QDir::toNativeSeparators(copy)));
                    self->compression_status(QStringLiteral("Cleaning failed (see the log); the shot is the original"), QStringLiteral("warn"));
                    self->sync_checks();
                    return;
                }
            }
            write_clean_sidecar(copy, *sidep);
            self->log(QStringLiteral("Clean compression: done; the cleaned copy is the shot now (Reconstruct > Clean "
                                     "compression again goes back to the original)"));
            self->open_media(copy);
            self->statusBar()->showMessage(QStringLiteral("Clean compression: using a cleaned copy (%1; block grid %2 -> %3)")
                                               .arg(sidep->filter).arg(sidep->grid_before, 0, 'f', 2).arg(sidep->grid_after, 0, 'f', 2), 10000);
            self->sync_checks();
            return;
        }
        const auto next = weak_next.lock();   // held by the running ffmpeg until it ends
        if (!next) return;
        if ((*jobs)[std::size_t(i)] == QStringList{QString::fromLatin1(kMotionJob)}) {
            // 5 Dec 2026: the motion clean, on a worker: decode | motion clean | encode.
            std::thread([self, ffmpeg, motion_job, next, i, jobs, sidep, total, stop] {
                auto last = std::chrono::steady_clock::now();
                const QString err = run_motion_clean(
                    ffmpeg, motion_job->decode, motion_job->encode, motion_job->w, motion_job->h, motion_job->chroma,
                    motion_job->sigma, motion_job->log_dir, [self, sidep, total, stop, &last](int f) {
                        if (stop->load()) return false;   // Stop
                        const auto now = std::chrono::steady_clock::now();
                        if (now - last < std::chrono::milliseconds(250)) return true;
                        last = now;
                        QMetaObject::invokeMethod(qApp, [self, sidep, f, total] {
                            if (!self) return;
                            self->statusBar()->showMessage(QStringLiteral("Clean compression: frame %1 of %2").arg(f).arg(total));
                            self->compression_status(QStringLiteral("Compression artifacts found (block grid %1): cleaning them in time "
                                                                    "and space, frame %2 of %3")
                                                         .arg(sidep->grid_before, 0, 'f', 2).arg(f).arg(total), QStringLiteral("busy"));
                        }, Qt::QueuedConnection);
                        return true;
                    });
                QMetaObject::invokeMethod(qApp, [self, err, next, i, jobs, sidep, motion_job, stop] {
                    if (!self || stop->load()) return;   // stopped: already tidied up
                    if (!err.isEmpty()) {   // the clean as before, without the motion clean
                        self->log(QStringLiteral("Clean compression: the motion clean did not run (%1); cleaning without it").arg(err));
                        (*jobs)[std::size_t(i)] = motion_job->fallback;
                        sidep->motion_radius = 0, sidep->motion_sigma = 0.0;
                        const QString said = QStringLiteral("motion clean (%1 frames)").arg(2 * kMotionCleanRadius + 1);
                        sidep->filter.replace(QStringLiteral(" + ") + said, QString());
                        sidep->filter.replace(said + QStringLiteral(" + "), QString());
                        sidep->filter.replace(said, QString());
                        (*next)(i);
                        return;
                    }
                    (*next)(i + 1);
                }, Qt::QueuedConnection);
            }).detach();
            return;
        }
        auto* p = new QProcess(self);
        QObject::connect(p, &QProcess::readyReadStandardOutput, p, [self, p, total, movie, sidep] {
            if (!self || !movie) return;
            const QString out = QString::fromUtf8(p->readAllStandardOutput());
            const qsizetype at = out.lastIndexOf(QStringLiteral("frame="));
            if (at < 0) return;
            const int f = out.mid(at + 6).section('\n', 0, 0).trimmed().toInt();
            self->statusBar()->showMessage(QStringLiteral("Clean compression: frame %1 of %2").arg(f).arg(total));
            self->compression_status(QStringLiteral("Compression artifacts found (block grid %1): cleaning them, frame %2 of %3")
                                         .arg(sidep->grid_before, 0, 'f', 2).arg(f).arg(total), QStringLiteral("busy"));
        });
        QObject::connect(p, &QProcess::finished, p, [self, p, i, next, total, movie, jobs, plain, sidep, stop, part](int code, QProcess::ExitStatus st) {
            p->deleteLater();
            if (!self || stop->load()) return;   // stopped: stop_clean_compression has tidied up
            if (st != QProcess::NormalExit || code != 0) {
                const QString err = QString::fromUtf8(p->readAllStandardError()).trimmed();
                // 1.5: an ffmpeg without the shadow clean's filters (an older one on the PATH): the block grid alone.
                if (sidep->shadows != ShadowClean::Off && !plain->empty() &&
                    (err.contains(QStringLiteral("No such filter")) || err.contains(QStringLiteral("not found")))) {
                    self->log(QStringLiteral("Clean compression: this ffmpeg cannot clean the shadows (%1); the block grid alone")
                                  .arg(err.section('\n', -1)));
                    *jobs = *plain;
                    plain->clear();
                    sidep->shadows = ShadowClean::Off;
                    sidep->qp = std::max(sidep->qp, 2);
                    sidep->filter = clean_filter(sidep->qp);
                    (*next)(0);
                    return;
                }
                self->cleaning_ = false;
                if (movie) QFile::remove(part);   // 11 Dec 2026 (audit M9): no half-written file left in the cache
                self->log(QStringLiteral("Clean compression: ffmpeg failed: %1").arg(err));
                self->statusBar()->showMessage(QStringLiteral("Clean compression failed (see the log)"), 8000);
                self->compression_status(QStringLiteral("Cleaning failed (see the log); the shot is the original"), QStringLiteral("warn"));
                self->sync_checks();
                return;
            }
            if (!movie) self->statusBar()->showMessage(QStringLiteral("Clean compression: still %1 of %2").arg(i + 1).arg(total));
            (*next)(i + 1);
        });
        self->clean_process_ = p;
        p->start(ffmpeg, (*jobs)[std::size_t(i)]);
    };
    (*next)(0);
}

void MainWindow::stop_clean_compression() {
    if (!cleaning_ || !clean_stop_) return;
    clean_stop_->store(true);   // the motion clean's worker reads it every frame; a QProcess is ended here
    if (clean_process_) {
        clean_process_->kill();
        clean_process_->waitForFinished(5000);
    }
    cleaning_ = false;
    clean_compare_pending_ = false;
    // The unfinished copy: a movie's own part file (11 Dec 2026, audit M9: never the finished copy's path, so a new run
    // started at once is never touched), or a folder of stills without its sidecar (never read as a copy). The motion
    // clean's worker may still be writing for a moment; its ffmpeg ends as soon as the worker sees the stop.
    const QString copy = clean_copy_;
    if (!copy.isEmpty() && QFileInfo(copy).isFile()) {
        QFile::remove(copy);
        QTimer::singleShot(3000, [copy] { QFile::remove(copy); });   // after the worker's ffmpeg let it go
    }
    log(QStringLiteral("Clean compression: stopped; the shot is still the original"));
    statusBar()->showMessage(QStringLiteral("Clean compression: stopped"), 5000);
    if (pixel_scan_) pixel_scan_->set_cleaning(false);
    compression_status(QStringLiteral("Stopped: the shot is still the original"), QStringLiteral("warn"), QStringLiteral("Check"));
    if (source_panel_) source_panel_->set_compression_busy(false);
    sync_checks();
}

}  // namespace rudra::app

namespace rudra::app {

// ---- 1.5 final (4 Dec 2026, design audit): the dead pixel fixer --------------------------------------------------------

namespace {
// 11 Dec 2026 (audit Mo7): off until the finder passes a held-out gate. A1 (10 Dec, registered before it ran) failed
// all four gates, among them a real thin highlight reported as stuck without a doubt, which the fix would have
// painted over in the master. The user can still turn the watch on in Dead pixels.
bool g_dead_watch_default = false;
}  // namespace
void set_dead_watch_default_for_tests(bool on) { g_dead_watch_default = on; }
bool dead_watch_default() { return g_dead_watch_default; }

namespace {
QString dead_fix_key(const QString& shot) {
    return QStringLiteral("deadPixels/fix/") + QString::fromLatin1(QCryptographicHash::hash(shot.toUtf8(), QCryptographicHash::Sha1).toHex());
}
}  // namespace

QString MainWindow::dead_pixel_shot() const {
    if (const auto side = shot_clean_sidecar()) return same_path(side->original);   // a cleaned copy: its original's fix
    return same_path(shot_source(shot_video_, frames_));
}

bool MainWindow::dead_pixel_fix_on() const {
    std::lock_guard lock(dead_fix_->mu);
    return !dead_fix_->pixels.empty();
}

void MainWindow::sync_dead_pixel_status() {
    // Called with every frame and every sync: the widgets are found once, and the line is worked out again only when
    // something it says has changed (it read the clean's sidecar from the disk each time).
    if (!health_dead_line_) health_dead_line_ = findChild<QLabel*>(QStringLiteral("healthDeadLine"));
    if (!health_dead_btn_) health_dead_btn_ = findChild<QPushButton*>(QStringLiteral("healthDead"));
    auto* line = health_dead_line_;
    auto* btn = health_dead_btn_;
    if (!line || !btn) return;
    std::size_t fixed = 0;
    {
        std::lock_guard lock(dead_fix_->mu);
        fixed = dead_fix_->pixels.size();
    }
    const QString raw = frames_.empty() ? QString() : shot_source(shot_video_, frames_);
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6").arg(raw).arg(dead_busy_).arg(fixed).arg(dead_read_shot_).arg(dead_found_.size())
                            .arg(dead_crowded_);
    if (key == dead_status_key_) return;
    dead_status_key_ = key;
    const QString shot = frames_.empty() ? QString() : dead_pixel_shot();
    QString say, go;
    if (shot.isEmpty()) say = QStringLiteral("Open a shot"), go = QStringLiteral("Find");
    else if (dead_busy_) say = QStringLiteral("Reading frames…"), go = QStringLiteral("Show");
    else if (dead_pixel_fix_on()) {
        std::lock_guard lock(dead_fix_->mu);
        const int n = int(dead_fix_->pixels.size());
        say = n == 1 ? QStringLiteral("Fixed: 1 pixel in every frame") : QStringLiteral("Fixed: %1 pixels in every frame").arg(n);
        go = QStringLiteral("Show");
    } else if (dead_read_shot_ == shot) {
        const int n = int(dead_found_.size());
        say = n == 0 && dead_crowded_ ? QStringLiteral("Cannot tell: the shot barely moves")
            : n == 0 ? QStringLiteral("None found on the sensor")
                     : n == 1 ? QStringLiteral("1 found on the sensor") : QStringLiteral("%1 found on the sensor").arg(n);
        go = n == 0 ? QStringLiteral("Show") : QStringLiteral("Fix");
    } else {
        say = QStringLiteral("Stuck sensor pixels"), go = QStringLiteral("Find");
    }
    line->setText(say);
    btn->setText(go);
}

void MainWindow::open_dead_pixels() {
    if (!dead_view_) return;
    if (frames_.empty()) {
        statusBar()->showMessage(QStringLiteral("Dead pixels: open a shot first"), 5000);
        return;
    }
    if (viewer_stack_->currentWidget() != dead_view_ && viewer_stack_->currentWidget() != pixel_scan_)
        pixel_scan_back_ = viewer_stack_->currentIndex();
    if (pixel_scan_ && pixel_scan_->active()) pixel_scan_->stop();
    const QString shot = dead_pixel_shot();
    const QString name = QFileInfo(shot).fileName();
    if (dead_read_shot_ != shot || dead_busy_) {
        dead_view_->show_busy(name);
        viewer_stack_->setCurrentWidget(dead_view_);
        if (!dead_busy_) find_dead_pixels(true);
        else dead_show_when_done_ = true;
        return;
    }
    // The frame as the file has it, at its own size and before any fix: the viewer's copy is a fitted preview (a pixel
    // is averaged away in it) and has the fix in it once it is on.
    QImage img;
#ifdef RUDRA_HAVE_STILL_DECODE
    if (current_ >= 0 && current_ < int(frames_.size()))
        if (auto file = ensure_frame_file(frames_[std::size_t(current_)]))
            if (auto d = decode_sdr_file(*file, exr_input_)) img = frame_codes(d->rgb);
#endif
    if (img.isNull())
        if (const SdrImage* s = frame_sdr()) img = frame_codes(*s);
    std::vector<DeadPixel> in_fix;
    {
        std::lock_guard lock(dead_fix_->mu);
        in_fix = dead_fix_->pixels;
    }
    dead_view_->set_undecided(dead_crowded_ && dead_found_.empty());
    dead_view_->set_evidence(dead_found_, dead_traces_, dead_stood_, dead_src_w_, dead_src_h_);
    dead_view_->show_result(img, dead_src_w_, dead_src_h_, dead_found_, dead_frames_read_, dead_pixel_fix_on(),
                            QStringLiteral("%1, frame %2").arg(name).arg(current_ + 1), in_fix);
    viewer_stack_->setCurrentWidget(dead_view_);
}

void MainWindow::close_dead_pixels() {
    if (!dead_view_) return;
    if (dead_view_->active()) dead_view_->stop();
    if (viewer_stack_->currentWidget() == dead_view_)
        viewer_stack_->setCurrentIndex(std::clamp(pixel_scan_back_, 0, viewer_stack_->count() - 1));
    if (viewer_stack_->currentWidget() == dead_view_ || viewer_stack_->currentWidget() == pixel_scan_)
        viewer_stack_->setCurrentIndex(0);
}

void MainWindow::maybe_find_dead_pixels() {
    // With every frame: once a shot has been tried, nothing more is read (no setting, no sidecar from the disk).
    if (dead_busy_ || frames_.empty()) return;
    const QString raw = shot_source(shot_video_, frames_);
    if (raw == dead_watch_tried_) return;
    if (!QSettings().value(QStringLiteral("deadPixels/watch"), dead_watch_default()).toBool()) {
        dead_watch_tried_ = raw;
        return;
    }
    if (play_state_->playing.load() || cleaning_ || clean_measuring_) return;   // not while playing, nor beside a clean
    const QString shot = dead_pixel_shot();
    dead_watch_tried_ = raw;
    if (shot.isEmpty() || shot == dead_read_shot_) return;
    find_dead_pixels(false);
}

void MainWindow::find_dead_pixels(bool show) {
#ifdef RUDRA_HAVE_STILL_DECODE
    if (dead_busy_ || frames_.empty()) return;
    const QString shot = dead_pixel_shot();
    // Up to 12 frames spread over the shot (all of a short one); a still or a pair cannot tell.
    const int n = int(frames_.size());
    const int want = std::min(n, QSettings().value(QStringLiteral("deadPixels/frames"), 12).toInt());
    std::vector<std::filesystem::path> picks;
    for (int k = 0; k < want; ++k) picks.push_back(frames_[std::size_t(want > 1 ? int(std::lround(double(k) * (n - 1) / (want - 1))) : 0)]);
    dead_busy_ = true;
    dead_show_when_done_ = show;
    sync_dead_pixel_status();
    log(QStringLiteral("Dead pixels: reading %1 frames of %2").arg(picks.size()).arg(QDir::toNativeSeparators(shot)));
    QPointer<MainWindow> self(this);
    const ExrInput exr = exr_input_;
    // 1.5 final (4 Dec 2026, Ahmed: "the app is slow"): a movie is read once, its keyframes only, as raw codes through
    // one ffmpeg (about 0.2 s for a 30 s 1080p clip, where 12 seeks to PNG took 7 s of every core). Any frame shows a
    // sensor's pixels, so keyframes are as good as any. Too few of them: the frames picked above, one by one.
    QString movie;
    int mw = 0, mh = 0;
    double spacing = 0.0;   // seconds between the keyframes read: twelve spread over the whole shot
    if (shot_video_ && shot_video_->stream) {
        movie = from_path(shot_video_->path);
        mw = shot_video_->stream->width, mh = shot_video_->stream->height;
        spacing = double(n) / std::max(1.0, shot_video_->fps.value_or(24.0)) / double(std::max(1, want));
    }
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    std::thread([self, picks = std::move(picks), exr, shot, movie, mw, mh, ffmpeg, spacing] {
        DeadPixelFinder finder;
        int w = 0, h = 0;
        QString problem;
        // 10 Dec 2026: the frames the finder was given, as 8-bit RGB, so each found spot's evidence (its patch and its
        // code against its ring in every frame) can be taken once the finder has said where they are.
        std::vector<QByteArray> kept;
        const auto keep = [&kept](const PlanarBuffer& b) {
            QByteArray a(qsizetype(b.width()) * b.height() * 3, Qt::Uninitialized);
            auto* o = reinterpret_cast<unsigned char*>(a.data());
            const qsizetype n = qsizetype(b.width()) * b.height();
            for (int c = 0; c < 3; ++c) {
                const float* pl = b.plane(c);
                for (qsizetype i = 0; i < n; ++i) o[i * 3 + c] = static_cast<unsigned char>(std::clamp(int(std::lround(pl[i] * 255.f)), 0, 255));
            }
            kept.push_back(std::move(a));
        };
        if (!movie.isEmpty() && !ffmpeg.isEmpty() && mw > 2 && mh > 2) {
            QProcess p;
            // 5 Dec 2026 (accuracy review): keyframes spread over the whole shot, not its first twelve. A finder needs the
            // scene to move under a fault; the first seconds of a shot often barely do.
            QStringList a{QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-nostdin"), QStringLiteral("-threads"),
                          QStringLiteral("2"), QStringLiteral("-skip_frame"), QStringLiteral("nokey"), QStringLiteral("-i"), movie};
            if (spacing > 0.05)
                a << QStringLiteral("-vf")
                  << QStringLiteral("select='isnan(prev_selected_t)+gte(t-prev_selected_t\\,%1)'").arg(spacing * 0.9, 0, 'f', 3);
            a << QStringLiteral("-vsync") << QStringLiteral("0") << QStringLiteral("-frames:v") << QStringLiteral("12")
              << QStringLiteral("-s") << QStringLiteral("%1x%2").arg(mw).arg(mh) << QStringLiteral("-f") << QStringLiteral("rawvideo")
              << QStringLiteral("-pix_fmt") << QStringLiteral("rgb24") << QStringLiteral("-");
            p.start(ffmpeg, a);
            if (p.waitForFinished(60000)) {
                const QByteArray all = p.readAllStandardOutput();
                const qsizetype one = qsizetype(mw) * mh * 3;
                for (qsizetype at = 0; at + one <= all.size(); at += one) {
                    PlanarBuffer b(3, mh, mw);
                    const auto* px = reinterpret_cast<const unsigned char*>(all.constData() + at);
                    for (int c = 0; c < 3; ++c) {
                        float* pl = b.plane(c);
                        for (qsizetype i = 0, n = qsizetype(mw) * mh; i < n; ++i) pl[i] = px[i * 3 + c] / 255.f;
                    }
                    if (finder.add(b)) kept.push_back(all.mid(at, one));
                }
                w = mw, h = mh;
            } else {
                p.kill();
                p.waitForFinished(2000);
            }
        }
        if (finder.frames() < 4) finder = DeadPixelFinder{}, kept.clear();   // too few keyframes to tell: the picked frames
        for (const auto& f : picks) {
            if (finder.frames() >= 4 && !movie.isEmpty()) break;
            auto file = ensure_frame_file(f);
            if (!file) {
                problem = QString::fromStdString(file.error().message);
                continue;
            }
            auto d = decode_sdr_file(*file, exr);
            if (!d) {
                problem = QString::fromStdString(d.error().message);
                continue;
            }
            w = d->rgb.width(), h = d->rgb.height();
            if (finder.add(d->rgb.buffer())) keep(d->rgb.buffer());
        }
        auto found = finder.result();
        const int read = finder.frames();
        const bool crowded = finder.crowded();
        auto stood = finder.stood_out_counts();
        std::vector<DeadPixelTrace> traces;
        if (!found.empty() && w > 0 && h > 0)
            for (const QByteArray& a : kept) {
                if (a.size() != qsizetype(w) * h * 3) continue;
                PlanarBuffer b(3, h, w);
                const auto* px = reinterpret_cast<const unsigned char*>(a.constData());
                for (int c = 0; c < 3; ++c) {
                    float* pl = b.plane(c);
                    for (qsizetype i = 0, n = qsizetype(w) * h; i < n; ++i) pl[i] = px[i * 3 + c] / 255.f;
                }
                add_dead_pixel_traces(b, found, traces);
            }
        kept.clear();
        QMetaObject::invokeMethod(qApp, [self, shot, found = std::move(found), read, w, h, problem, crowded, stood = std::move(stood),
                                         traces = std::move(traces)]() mutable {
            if (!self) return;
            self->dead_busy_ = false;
            self->dead_read_shot_ = shot;
            self->dead_crowded_ = crowded && found.empty();
            if (self->dead_crowded_)
                self->log(QStringLiteral("Dead pixels: too many small spots stay in the same place over the %1 frames read (the "
                                         "shot barely moves): the finder cannot tell the sensor's from the scene's").arg(read));
            self->dead_found_ = std::move(found);
            self->dead_traces_ = std::move(traces);
            self->dead_stood_ = std::move(stood);
            self->dead_frames_read_ = read;
            self->dead_src_w_ = w, self->dead_src_h_ = h;
            if (!problem.isEmpty()) self->log(QStringLiteral("Dead pixels: a frame could not be read: %1").arg(problem));
            QStringList where;
            for (const auto& d : self->dead_found_)
                if (where.size() < 8)
                    where << QStringLiteral("%1 at %2,%3%4").arg(QString::fromLatin1(dead_pixel_kind_name(d.kind))).arg(d.x).arg(d.y)
                                 .arg(d.doubt == DeadPixelDoubt::None ? QString() : QStringLiteral(" (could be the scene)"));
            self->log(QStringLiteral("Dead pixels: %1 frames read, %2 found%3").arg(read).arg(self->dead_found_.size())
                          .arg(where.isEmpty() ? QString() : QStringLiteral(" (") + where.join(QStringLiteral("; ")) + QStringLiteral(")")));
            self->sync_dead_pixel_status();
            if (self->library_)   // 1.5 final: the Dead pixels smart bin
                if (MediaClip* c = self->library_->find(shot); c && c->dead_pixels != !self->dead_found_.empty()) {
                    c->dead_pixels = !self->dead_found_.empty();
                    self->save_library();
                    self->refresh_library();
                }
            const bool show = self->dead_show_when_done_ || (self->dead_view_ && self->dead_view_->active());
            self->dead_show_when_done_ = false;
            if (show && !self->frames_.empty() && self->dead_pixel_shot() == shot) self->open_dead_pixels();
        }, Qt::QueuedConnection);
    }).detach();
#else
    (void)show;
    statusBar()->showMessage(QStringLiteral("Dead pixels: this build has no still decode"), 5000);
#endif
}

void MainWindow::set_dead_pixel_fix(bool on) {
    const QString shot = dead_pixel_shot();
    if (shot.isEmpty()) return;
    // 5 Dec 2026: what the page has ticked (a spot that could be the scene is out until the user adds it); without the
    // page, every spot the finder is sure of.
    std::vector<DeadPixel> pick;
    if (on) {
        const auto& shown = dead_view_ ? dead_view_->pixels() : std::vector<DeadPixel>{};
        const bool same = shown.size() == dead_found_.size() &&
                          std::all_of(dead_found_.begin(), dead_found_.end(), [&](const DeadPixel& d) {
                              return std::any_of(shown.begin(), shown.end(), [&](const DeadPixel& e) { return e.x == d.x && e.y == d.y; });
                          });
        if (same) pick = dead_view_->chosen();
        else
            for (const auto& d : dead_found_)
                if (d.doubt == DeadPixelDoubt::None) pick.push_back(d);
    }
    {
        std::lock_guard lock(dead_fix_->mu);
        dead_fix_->pixels = pick;
        dead_fix_->w = dead_src_w_, dead_fix_->h = dead_src_h_;
    }
    QSettings st;
    if (on && !pick.empty()) {
        st.setValue(dead_fix_key(shot), QString::fromStdString(dead_pixels_json(pick)));
        st.setValue(dead_fix_key(shot) + QStringLiteral("_size"), QSize(dead_src_w_, dead_src_h_));
    } else {
        st.remove(dead_fix_key(shot));
        st.remove(dead_fix_key(shot) + QStringLiteral("_size"));
    }
    log(on ? QStringLiteral("Dead pixels: %1 fixed in every frame of %2 (the source file is not changed)")
                 .arg(pick.size()).arg(QFileInfo(shot).fileName())
           : QStringLiteral("Dead pixels: the fix is off for %1").arg(QFileInfo(shot).fileName()));
    sync_dead_pixel_status();
    // The frames decode again with it (the viewer, the next render).
    if (!frames_.empty()) start_engine(frames_, current_);
}

void MainWindow::load_dead_pixel_fix() {
    const QString shot = frames_.empty() ? QString() : dead_pixel_shot();
    std::vector<DeadPixel> px;
    int w = 0, h = 0;
    if (!shot.isEmpty()) {
        QSettings st;
        if (st.contains(dead_fix_key(shot))) {
            px = dead_pixels_from_json(st.value(dead_fix_key(shot)).toString().toStdString());
            const QSize sz = st.value(dead_fix_key(shot) + QStringLiteral("_size")).toSize();
            w = sz.width(), h = sz.height();
            if (dead_read_shot_ != shot) {   // a fix kept from before: the page shows it
                dead_read_shot_ = shot;
                dead_crowded_ = false;
                dead_found_ = px;
                dead_frames_read_ = 0;
                dead_src_w_ = w, dead_src_h_ = h;
            }
        }
    }
    std::lock_guard lock(dead_fix_->mu);
    dead_fix_->pixels = std::move(px);
    dead_fix_->w = w, dead_fix_->h = h;
}


// ---- 1.5 row 72: how the shot's highlights end ----------------------------------------------------------------

QString MainWindow::shot_highlights_key() const {
    return frames_.empty() ? QString() : same_path(shot_source(shot_video_, frames_));
}

void MainWindow::start_shot_highlights() {
    // 9 Dec 2026 (configs/experiments/row72_auto_source_softroll_1_5.json, gate passed): up to 12 frames spread over the
    // shot, each measured at 960 wide (core/highlight_end.hpp), off the UI thread; the Source card and Auto read the
    // mean. A movie is read as the dead pixel finder reads it, its keyframes spread over the shot through one ffmpeg,
    // scaled to 960 wide by area as the gate read its check shots; too few keyframes, or stills: the frames picked.
    const QString key = shot_highlights_key();
    shot_highlights_for_ = key;
    shot_highlights_.reset();
    if (key.isEmpty() || shot_has_exr()) return;   // EXR frames are linear: no SDR curve to read from them
    const int n = int(frames_.size());
    std::vector<std::filesystem::path> picks;
    for (int i : highlight_end_picks(n)) picks.push_back(frames_[std::size_t(i)]);
    QString movie;
    int mw = 0, mh = 0;
    double spacing = 0.0;   // seconds between the keyframes read: twelve spread over the whole shot
    if (shot_video_ && shot_video_->stream) {
        movie = from_path(shot_video_->path);
        mw = shot_video_->stream->width, mh = shot_video_->stream->height;
        spacing = double(n) / std::max(1.0, shot_video_->fps.value_or(24.0)) / double(kHighlightEndFrames);
    }
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    const ExrInput exr = exr_input_;
    const QPointer<MainWindow> self(this);
    std::thread([self, key, picks = std::move(picks), movie, mw, mh, spacing, ffmpeg, exr] {
        std::vector<HighlightEnd> read;
        if (!movie.isEmpty() && !ffmpeg.isEmpty() && mw > 2 && mh > 2) {
            const int ow = std::min(mw, kHighlightEndWidth);
            const int oh = std::max(2, int(std::lround(double(mh) * double(ow) / double(mw) / 2.0)) * 2);
            QStringList vf;
            if (spacing > 0.05)
                vf << QStringLiteral("select='isnan(prev_selected_t)+gte(t-prev_selected_t\\,%1)'").arg(spacing * 0.9, 0, 'f', 3);
            vf << QStringLiteral("scale=%1:%2:flags=area").arg(ow).arg(oh);
            QProcess p;
            p.start(ffmpeg, {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-nostdin"), QStringLiteral("-threads"),
                             QStringLiteral("2"), QStringLiteral("-skip_frame"), QStringLiteral("nokey"), QStringLiteral("-i"), movie,
                             QStringLiteral("-vf"), vf.join(QLatin1Char(',')), QStringLiteral("-vsync"), QStringLiteral("0"),
                             QStringLiteral("-frames:v"), QString::number(kHighlightEndFrames), QStringLiteral("-f"),
                             QStringLiteral("rawvideo"), QStringLiteral("-pix_fmt"), QStringLiteral("rgb24"), QStringLiteral("-")});
            if (p.waitForFinished(60000)) {
                const QByteArray all = p.readAllStandardOutput();
                const qsizetype one = qsizetype(ow) * oh * 3;
                for (qsizetype at = 0; at + one <= all.size(); at += one) {
                    PlanarBuffer b(3, oh, ow);
                    const auto* px = reinterpret_cast<const unsigned char*>(all.constData() + at);
                    for (int c = 0; c < 3; ++c) {
                        float* pl = b.plane(c);
                        for (qsizetype i = 0, k = qsizetype(ow) * oh; i < k; ++i) pl[i] = px[i * 3 + c] / 255.f;
                    }
                    read.push_back(highlight_end_frame(b));
                }
            } else {
                p.kill();
                p.waitForFinished(2000);
            }
        }
#ifdef RUDRA_HAVE_STILL_DECODE
        if (read.size() < 4) {   // too few keyframes to stand for the shot, or stills: the frames picked, one by one
            read.clear();
            for (const auto& f : picks) {
                auto file = ensure_frame_file(f);
                if (!file) continue;
                auto d = decode_sdr_file(*file, exr);
                if (!d) continue;
                read.push_back(highlight_end_frame(d->rgb.buffer()));
            }
        }
#else
        (void)exr;
#endif
        std::optional<HighlightEnd> found;
        if (!read.empty()) found = highlight_end_mean(read);
        QMetaObject::invokeMethod(qApp, [self, key, found] {
            if (!self || self->shot_highlights_for_ != key) return;
            self->shot_highlights_ = found;
            if (found) {
                const PictureSource ps = source_from_highlights(*found);
                const auto lab = source_curve_label(ps.curve);
                self->log(QStringLiteral("Source: the shot's highlights on %1 frame(s): %2; suggests %3")
                              .arg(found->frames)
                              .arg(QString::fromStdString(ps.reason), QString::fromUtf8(lab.data(), int(lab.size()))));
            }
            self->inspect_source();
        }, Qt::QueuedConnection);
    }).detach();
}

}  // namespace rudra::app
