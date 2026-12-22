#include "media_scan.hpp"

#include <cmath>

#include <QColorSpace>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QProcess>

#include <algorithm>
#include <map>
#include <vector>

#include "media_library.hpp"
#include "rudra/media/sequence.hpp"

namespace rudra::app {

FrameCodes frame_codes(const QImage& in) {
    FrameCodes r;
    if (in.isNull()) return r;
    const QImage img = in.convertToFormat(QImage::Format_RGB888);
    const int w = img.width(), h = img.height();
    std::vector<std::uint8_t> top(std::size_t(w) * std::size_t(h));
    for (int y = 0; y < h; ++y) {
        const uchar* p = img.constScanLine(y);
        for (int x = 0; x < w; ++x) top[std::size_t(y) * w + x] = std::max({p[3 * x], p[3 * x + 1], p[3 * x + 2]});
    }
    // Black bars: whole rows / columns at code 4 or less are not picture.
    std::vector<char> bar_row(std::size_t(h), 1), bar_col(std::size_t(w), 1);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (top[std::size_t(y) * w + x] > 4) bar_row[std::size_t(y)] = bar_col[std::size_t(x)] = 0;
    std::size_t clipped = 0, crushed = 0, picture = 0;
    for (int y = 0; y < h; ++y) {
        if (bar_row[std::size_t(y)]) continue;
        for (int x = 0; x < w; ++x) {
            if (bar_col[std::size_t(x)]) continue;
            const std::uint8_t c = top[std::size_t(y) * w + x];
            ++picture;
            clipped += c >= 254;
            crushed += c <= 1;
        }
    }
    const std::size_t all = std::size_t(w) * std::size_t(h);
    r.clipped_pct = all ? 100.0 * double(clipped) / double(all) : 0.0;
    r.crushed_pct = picture ? 100.0 * double(crushed) / double(picture) : 0.0;
    return r;
}

namespace {

QImage read_still(const QString& path) {
    QImageReader r(path);
    r.setAutoTransform(true);
    QImage img = r.read();
    // Big frames are looked at with every 2nd (4th) pixel: the codes stay what they are.
    while (!img.isNull() && img.width() > 2400) img = img.scaled(img.width() / 2, img.height() / 2, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    return img;
}

QImage movie_frame(const QString& ffmpeg, const QString& path, double at) {
    QProcess p;
    // Nearest-neighbour down to 960 wide at most, so every code is one the file holds.
    p.start(ffmpeg, {"-v", "error", "-ss", QString::number(at, 'f', 3), "-i", path, "-frames:v", "1", "-vf",
                     "scale='min(960,iw)':-2:flags=neighbor", "-f", "image2pipe", "-vcodec", "png", "-pix_fmt", "rgb24", "-"});
    if (!p.waitForFinished(30000) || p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
        p.kill();
        return {};
    }
    return QImage::fromData(p.readAllStandardOutput(), "PNG");
}

double movie_seconds(const QString& ffprobe, const QString& path, QSize* size) {
    QProcess p;
    p.start(ffprobe, {"-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height,duration:format=duration", "-of",
                      "default=noprint_wrappers=1", path});
    if (!p.waitForFinished(10000) || p.exitCode() != 0) {
        p.kill();
        return -1.0;
    }
    // The video stream's own length first: the file's can be the audio's, longer (a seek past the
    // last frame reads nothing).
    double d = -1.0;
    int w = 0, h = 0;
    for (const QString& line : QString::fromUtf8(p.readAllStandardOutput()).split('\n')) {
        const QString l = line.trimmed();
        bool ok = false;
        if (l.startsWith("duration=")) {
            const double v = l.mid(9).toDouble(&ok);
            if (ok && v > 0 && (d < 0 || v < d)) d = v;
        }
        else if (l.startsWith("width=")) w = l.mid(6).toInt();
        else if (l.startsWith("height=")) h = l.mid(7).toInt();
    }
    if (size) *size = QSize(w, h);
    return d;
}

}  // namespace

QJsonObject probe_movie_meta(const QString& path, const QString& ffprobe) {
    QProcess p;
    p.start(ffprobe, {"-v", "error", "-select_streams", "v:0", "-show_entries",
                      "stream=codec_name,profile,pix_fmt,r_frame_rate,avg_frame_rate,nb_frames,bits_per_raw_sample,duration,"
                      "color_primaries,color_transfer,color_space,color_range,field_order:stream_tags=timecode,reel_name:"
                      "format=duration,format_name:format_tags=timecode,reel_name,com.apple.quicktime.reel",
                      "-of", "json", path});
    if (!p.waitForFinished(10000) || p.exitCode() != 0) {
        p.kill();
        return {};
    }
    const QJsonObject root = QJsonDocument::fromJson(p.readAllStandardOutput()).object();
    const QJsonArray streams = root.value("streams").toArray();
    if (streams.isEmpty()) return {};
    const QJsonObject st = streams.first().toObject(), fmt = root.value("format").toObject();
    const QJsonObject st_tags = st.value("tags").toObject(), fmt_tags = fmt.value("tags").toObject();
    QJsonObject m;
    auto rate = [](const QString& r) {
        const QStringList nd = r.split('/');
        const double n = nd.value(0).toDouble(), d = nd.size() > 1 ? nd[1].toDouble() : 1.0;
        return d > 0 ? n / d : 0.0;
    };
    double fps = rate(st.value("r_frame_rate").toString());
    if (fps <= 0 || fps > 1000) fps = rate(st.value("avg_frame_rate").toString());
    if (fps > 0 && fps < 1000) m["fps"] = std::round(fps * 1000.0) / 1000.0;
    double dur = st.value("duration").toString().toDouble();
    if (dur <= 0) dur = fmt.value("duration").toString().toDouble();
    if (dur > 0) m["seconds"] = std::round(dur * 1000.0) / 1000.0;
    int frames = st.value("nb_frames").toString().toInt();
    if (frames <= 0 && dur > 0 && fps > 0) frames = int(std::lround(dur * fps));
    if (frames > 0) m["frames"] = frames;
    QString codec = st.value("codec_name").toString();
    static const std::map<QString, QString> nice = {{"h264", "H.264"}, {"hevc", "HEVC"}, {"prores", "ProRes"},
                                                    {"dnxhd", "DNxHD/HR"}, {"av1", "AV1"}, {"vp9", "VP9"},
                                                    {"mpeg2video", "MPEG-2"}, {"mjpeg", "Motion JPEG"}, {"cfhd", "CineForm"}};
    if (const auto it = nice.find(codec); it != nice.end()) codec = it->second;
    const QString profile = st.value("profile").toString();
    if (!codec.isEmpty()) m["codec"] = profile.isEmpty() || profile == "unknown" ? codec : codec + QStringLiteral(" ") + profile;
    const QString pix = st.value("pix_fmt").toString();
    if (!pix.isEmpty()) {
        m["pix_fmt"] = pix;
        int bits = st.value("bits_per_raw_sample").toString().toInt();
        if (bits <= 0) bits = pix.contains("16") ? 16 : pix.contains("12") ? 12 : pix.contains("10") ? 10 : 8;
        m["bits"] = bits;
        m["chroma"] = pix.contains("444") ? "4:4:4" : pix.contains("422") ? "4:2:2" : pix.contains("420") ? "4:2:0" : QString();
    }
    for (const auto& [key, ff] : std::vector<std::pair<const char*, const char*>>{
             {"primaries", "color_primaries"}, {"transfer", "color_transfer"}, {"matrix", "color_space"}, {"range", "color_range"},
             {"field_order", "field_order"}})
        if (const QString v = st.value(QLatin1String(ff)).toString(); !v.isEmpty() && v != "unknown") m[QLatin1String(key)] = v;
    const QString tc = !st_tags.value("timecode").toString().isEmpty() ? st_tags.value("timecode").toString() : fmt_tags.value("timecode").toString();
    if (!tc.isEmpty()) m["timecode"] = tc;
    QString reel = st_tags.value("reel_name").toString();
    if (reel.isEmpty()) reel = fmt_tags.value("reel_name").toString();
    if (reel.isEmpty()) reel = fmt_tags.value("com.apple.quicktime.reel").toString();
    if (!reel.isEmpty()) m["reel"] = reel;
    m["format"] = QFileInfo(path).suffix().toUpper();
    return m;
}

namespace {

QJsonObject still_meta(const QString& path, const QImage& first) {
    QJsonObject m;
    QImageReader r(path);
    const QSize sz = r.size().isValid() ? r.size() : first.size();
    if (sz.isValid()) {
        m["width"] = sz.width();
        m["height"] = sz.height();
    }
    const QImage::Format f = first.format();
    const int bits = f == QImage::Format_RGBA64 || f == QImage::Format_RGBX64 || f == QImage::Format_RGBA64_Premultiplied ||
                             f == QImage::Format_Grayscale16
                         ? 16
                     : f == QImage::Format_RGBA32FPx4 || f == QImage::Format_RGBX32FPx4 ? 32
                     : f == QImage::Format_RGBA16FPx4 || f == QImage::Format_RGBX16FPx4 ? 16
                                                                                         : 8;
    if (!first.isNull()) m["bits"] = bits;
    m["format"] = QFileInfo(path).suffix().toUpper() == "JPEG" ? QStringLiteral("JPG") : QFileInfo(path).suffix().toUpper();
    if (!first.colorSpace().isValid()) m["primaries"] = QStringLiteral("untagged");
    else if (const QString d = first.colorSpace().description(); !d.isEmpty()) m["primaries"] = d;
    return m;
}

}  // namespace

MediaScan scan_media_file(const QString& path, const QString& ffmpeg, const QString& ffprobe,
                          std::function<bool()> before_seek) {
    MediaScan s;
    s.path = path;
    const QString kind = MediaLibrary::kind_of(path);
    std::vector<QImage> frames;
    if (kind == "still") {
        frames.push_back(read_still(path));
        s.meta = still_meta(path, frames.back());
    } else if (kind == "folder") {
        QStringList filters;
        for (const auto& suf : frame_suffixes()) filters << QStringLiteral("*") + QString::fromStdString(suf);
        const QStringList all = QDir(path).entryList(filters, QDir::Files, QDir::Name);
        if (!all.isEmpty()) s.length = QStringLiteral("%1 f").arg(all.size());
        if (!all.isEmpty())
            for (double f : {0.1, 0.5, 0.9}) {
                const int i = std::clamp(int(f * (all.size() - 1) + 0.5), 0, int(all.size()) - 1);
                frames.push_back(read_still(QDir(path).filePath(all[i])));
            }
        if (!all.isEmpty()) {   // 1.5: the bin's columns, and 8 frames for scrubbing on hover
            s.meta = still_meta(QDir(path).filePath(all.front()), frames.empty() ? QImage() : frames.front());
            s.meta["frames"] = int(all.size());
            static const QRegularExpression num(QStringLiteral("(\\d+)(?=\\.[^.]+$)"));
            const auto a = num.match(all.front()), b = num.match(all.back());
            if (a.hasMatch()) s.meta["first"] = a.captured(1).toInt();
            if (b.hasMatch()) s.meta["last"] = b.captured(1).toInt();
            const int n = std::min<int>(8, int(all.size()));
            for (int k = 0; k < n && all.size() > 1; ++k) {
                const int i = n == 1 ? 0 : int(std::lround(double(k) * double(all.size() - 1) / double(n - 1)));
                QImageReader r(QDir(path).filePath(all[i]));
                r.setAutoTransform(true);
                if (r.size().isValid()) r.setScaledSize(r.size().scaled(240, 136, Qt::KeepAspectRatioByExpanding));
                const QImage im = r.read();
                if (!im.isNull()) s.strip.push_back(im);
            }
        }
    } else {
        QSize size;
        const double d = movie_seconds(ffprobe, path, &size);
        if (d < 0) {
            s.error = QStringLiteral("ffprobe could not read it");
            return s;
        }
        if (size.isValid() && size.width() > 0) s.info = QStringLiteral("%1×%2").arg(size.width()).arg(size.height());
        {   // 1.5: the clip's length on its card, as a bin shows it
            const int secs = int(std::lround(d));
            s.length = secs >= 3600 ? QStringLiteral("%1:%2:%3").arg(secs / 3600).arg(secs / 60 % 60, 2, 10, QLatin1Char('0')).arg(secs % 60, 2, 10, QLatin1Char('0'))
                                    : QStringLiteral("%1:%2").arg(secs / 60).arg(secs % 60, 2, 10, QLatin1Char('0'));
        }
        s.meta = probe_movie_meta(path, ffprobe);
        if (size.isValid() && size.width() > 0) {
            s.meta["width"] = size.width();
            s.meta["height"] = size.height();
        }
        for (double f : {0.1, 0.5, 0.9}) {
            if (before_seek && !before_seek()) return {};
            QImage img = movie_frame(ffmpeg, path, std::max(0.0, d * f));
            if (img.isNull() && before_seek && !before_seek()) return {};
            if (img.isNull()) img = movie_frame(ffmpeg, path, std::max(0.0, d * f * 0.5));   // past the last frame: earlier
            frames.push_back(img);
        }
        // 1.5: 8 small frames across it for scrubbing on hover (the three above are three of them).
        for (int k = 0; k < 8; ++k) {
            const double f = 0.02 + 0.94 * double(k) / 7.0;
            if (before_seek && !before_seek()) return {};
            QImage img = movie_frame(ffmpeg, path, std::max(0.0, d * f));
            if (img.isNull()) continue;
            s.strip.push_back(img.scaled(240, 136, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
        }
    }
    frames.erase(std::remove_if(frames.begin(), frames.end(), [](const QImage& i) { return i.isNull(); }), frames.end());
    if (frames.empty()) {
        if (s.error.isEmpty()) s.error = QStringLiteral("no frame could be read");
        return s;
    }
    for (const QImage& f : frames) {
        const FrameCodes c = frame_codes(f);
        s.clipped_pct = std::max(s.clipped_pct, c.clipped_pct);
        s.crushed_pct = std::max(s.crushed_pct, c.crushed_pct);
    }
    s.frames = int(frames.size());
    const QImage& mid = frames[frames.size() / 2];
    s.thumb = mid.scaled(352, 200, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    if (s.info.isEmpty() && kind != "movie") {
        const QSize sz = kind == "still" ? QImageReader(path).size() : QSize();
        s.info = sz.isValid() ? QStringLiteral("%1×%2").arg(sz.width()).arg(sz.height())
                              : QStringLiteral("%1×%2").arg(mid.width()).arg(mid.height());
    }
    s.ok = true;
    return s;
}

}  // namespace rudra::app
