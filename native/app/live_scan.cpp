#include "live_scan.hpp"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QStandardPaths>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSettings>
#include <QStyle>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

#include "pixel_scan.hpp"
#include "rudra/media/video_decode.hpp"
#include "rudra/media/video_probe.hpp"
#include "rudra/platform/process.hpp"
#include "theme.hpp"

namespace fs = std::filesystem;

namespace rudra::app {

namespace {

// The studio theme's colours as the A8 board draws them (the page's style sheet takes the theme by name, themed()).
const QColor kBg(0x0f, 0x0f, 0x10), kCard(0x23, 0x23, 0x25), kRaise(0x2c, 0x2c, 0x2e), kLine(0x3a, 0x3a, 0x3c),
    kInk(0xf5, 0xf5, 0xf5), kInk2(0xd1, 0xd1, 0xd6), kInk3(0xa1, 0xa1, 0xa6), kInk4(0x8e, 0x8e, 0x93),
    kLow(0x63, 0x63, 0x66), kGold(0xff, 0x9f, 0x0a), kGoldText(0xff, 0xb3, 0x40), kRed(0xff, 0x45, 0x3a),
    kRedText(0xff, 0x69, 0x61), kOk(0x30, 0xd1, 0x58), kScan(0x64, 0xd2, 0xff), kBlue(0x0a, 0x84, 0xff),
    kViolet(0xbf, 0x5a, 0xf2), kIndigo(0x5e, 0x5c, 0xe6), kEmpty(0x2c, 0x2c, 0x2e);

constexpr int kQueue = 6;              // measured frames waiting for the screen
constexpr double kOffer = 0.10;        // above it, Clean is offered
constexpr double kHigh = 0.20, kMedium = 0.13;   // an event's severity
constexpr int kBars = 126;             // about this many measured frames over a shot
constexpr int kKeepCodes = 12;
constexpr std::size_t kListed = 5;      // events listed in the panel         // events that keep their full-size frame (the one-frame check)
constexpr int kToneEdge[kLiveTones + 1] = {0, 11, 22, 32, 43, 53, 256};
const char* const kToneName[kLiveTones] = {"0–10", "11–21", "22–31", "32–42", "43–52", "53 and up"};

const char* kLiveStyle = R"(
#liveScan { background: {bg}; }
#liveScanHead { background: {panel}; border-bottom: 1px solid {line}; }
#liveScanPanel { background: {panel}; border: 0; border-left: 1px solid {line}; }
#liveScanPanelBody { background: {panel}; }
#liveScan QPushButton { background: {raise}; color: {ink}; border: 1px solid {line}; border-radius: 10px;
    padding: 0px 14px; font-family: "Geist"; font-size: 14px; min-height: 36px; }
#liveScan QPushButton:hover { background: {line}; }
#liveScan QPushButton:disabled { color: {ink-4}; }
#liveScan QPushButton#liveBack { background: transparent; border: 0; color: {accent-line}; font-size: 13px; min-height: 28px; padding: 0px 4px; }
#liveScan QPushButton#livePause, #liveScan QPushButton#liveRestart, #liveScan QPushButton#liveExport, #liveScan QPushButton#liveClean { padding: 0px 6px; }
#liveScan QPushButton#liveClean[ready="true"] { background: {accent}; border: 0; color: {white}; font-weight: 600; }
#liveScan QPushButton#liveClean[ready="true"]:hover { background: {accent-line}; }
#liveScan QPushButton#liveBlocks, #liveScan QPushButton#liveLiftDown, #liveScan QPushButton#liveLiftUp,
#liveScan QPushButton#liveStrength { font-size: 12px; min-height: 30px; max-height: 30px; padding: 0px 10px; border-radius: 8px; }
#liveScan QPushButton#liveBlocks[on="true"] { background: {line}; border-color: {ink-4}; }
#liveScan QPushButton#liveBlocks[on="false"] { background: transparent; }
#liveScan QPushButton#liveLiftDown, #liveScan QPushButton#liveLiftUp { padding: 0px; min-width: 28px; max-width: 28px; }
#liveEvents QPushButton { min-height: 32px; max-height: 32px; border-radius: 10px; padding: 0px; background: transparent; }
#liveEventTc { color: {ink}; font-family: "Geist Mono"; font-size: 12px; }
#liveEventWhat { color: #a1a1a6; font-family: "Geist"; font-size: 12px; }
#liveEventPeak { font-family: "Geist"; font-size: 13px; font-weight: 600; }
#liveEvents QPushButton[on="true"] { background: {raise}; border-color: {accent}; }
#liveHeadTitle { color: {ink}; font-family: "Geist"; font-size: 13px; font-weight: 600; }
#liveHeadSub, #liveFrameNo { color: #a1a1a6; font-family: "Geist"; font-size: 11px; }
#liveTc { color: {ink}; font-family: "Geist Mono"; font-size: 20px; font-weight: 500; }
#liveSection { color: #a1a1a6; font-family: "Geist"; font-size: 11px; font-weight: 600; letter-spacing: 1px; }
#liveTitle { font-family: "Geist"; font-size: 24px; font-weight: 600; }
#liveSay { color: {ink-2}; font-family: "Geist"; font-size: 13px; }
#liveRead, #liveElapsed, #liveNote, #liveScopeNote, #liveScopeLegend, #liveEventsNone, #liveEventsMore, #liveLift { color: #a1a1a6; font-family: "Geist"; font-size: 12px; }
#liveLift { color: {ink}; font-family: "Geist Mono"; }
#liveKeyPill { color: {bg}; background: {scan}; border-radius: 11px; padding: 3px 10px; font-family: "Geist"; font-size: 12px; font-weight: 600; }
#liveSharePill { background: {raise}; border-radius: 11px; padding: 3px 10px; font-family: "Geist"; font-size: 12px; font-weight: 600; }
#liveSpeed, #liveSide, #liveViews { background: {bg}; border-radius: 8px; }
#liveSpeed QPushButton, #liveSide QPushButton, #liveViews QPushButton { background: transparent; border: 0;
    border-radius: 6px; color: {ink}; font-size: 12px; min-height: 26px; padding: 0px 12px; }
#liveSpeed QPushButton:checked, #liveSide QPushButton:checked, #liveViews QPushButton:checked { background: {line}; }
#liveViews QPushButton:disabled { color: {ink-4}; }
#liveProgress { background: {line}; border: 0; border-radius: 3px; max-height: 6px; min-height: 6px; }
#liveProgress::chunk { background: {accent}; border-radius: 3px; }
)";

QString themed(QString s) {
    static const QRegularExpression token(QStringLiteral("\\{([a-z0-9-]+)\\}"));
    QRegularExpressionMatch m;
    while ((m = token.match(s)).hasMatch()) {
        QColor c = m.captured(1) == "scan" ? kScan : theme_colour(m.captured(1));
        s.replace(m.capturedStart(), m.capturedLength(), c.name());
    }
    return s;
}

QString clock(double seconds) {
    const int s = std::max(0, int(std::lround(seconds)));
    return QStringLiteral("%1:%2").arg(s / 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
}

QString pct(double share, int decimals = 0) { return QStringLiteral("%1%").arg(std::max(0.0, share) * 100.0, 0, 'f', decimals); }

QColor mix(const QColor& a, const QColor& b, double t, int alpha) {
    t = std::clamp(t, 0.0, 1.0);
    return QColor(int(a.red() + (b.red() - a.red()) * t), int(a.green() + (b.green() - a.green()) * t),
                  int(a.blue() + (b.blue() - a.blue()) * t), alpha);
}

// A block's colour by how hard its edges step against its inside: blue clean, violet nearly, amber blocky, red very.
QRgb heat_rgb(float r) {
    QColor c;
    if (r < 1.0f) c = QColor(kBlue.red(), kBlue.green(), kBlue.blue(), 60);
    else if (r < 1.5f) c = mix(kBlue, kViolet, (r - 1.0) / 0.5, 120);
    else c = mix(kGold, kRed, (r - 1.5) / 1.5, 175);
    return qPremultiply(c.rgba());
}

std::array<uchar, 256> lift_lut(double ev) {
    std::array<uchar, 256> t{};
    for (int c = 0; c < 256; ++c)
        t[std::size_t(c)] = uchar(std::clamp(int(std::lround(std::pow(std::pow(c / 255.0, 2.4) * std::pow(2.0, ev), 1.0 / 2.4) * 255.0)), 0, 255));
    return t;
}

QImage lift_image(const QImage& codes, int ev) {
    if (codes.isNull()) return {};
    return scan_lifted(codes.format() == QImage::Format_RGB888 ? codes : codes.convertToFormat(QImage::Format_RGB888), double(ev));
}

// The Heat view's picture: the frame lifted +3 stops, grey, cooled and dimmed so the colours read.
QImage heat_plate(const QImage& display) {
    QImage l = lift_image(display, 3);
    if (l.isNull()) return l;
    QImage out(l.size(), QImage::Format_RGB888);
    for (int y = 0; y < l.height(); ++y) {
        const uchar* r = l.constScanLine(y);
        uchar* o = out.scanLine(y);
        for (int x = 0; x < l.width(); ++x) {
            const double g = (0.2126 * r[3 * x] + 0.7152 * r[3 * x + 1] + 0.0722 * r[3 * x + 2]) * 0.5;
            o[3 * x] = uchar(std::min(255.0, g * 0.9)), o[3 * x + 1] = uchar(std::min(255.0, g * 0.95)),
                  o[3 * x + 2] = uchar(std::min(255.0, g * 1.05));
        }
    }
    return out;
}

QString codec_words(const std::string& codec) {
    static const std::map<std::string, QString> names = {
        {"h264", "H.264"}, {"hevc", "HEVC"}, {"prores", "ProRes"}, {"mpeg2video", "MPEG-2"}, {"vp9", "VP9"},
        {"av1", "AV1"}, {"ffv1", "FFV1"}, {"dnxhd", "DNxHD"}, {"mjpeg", "Motion JPEG"}, {"mpeg4", "MPEG-4"}};
    const auto it = names.find(codec);
    return it != names.end() ? it->second : QString::fromStdString(codec).toUpper();
}

QString chroma_words(const std::string& pix) {
    const QString p = QString::fromStdString(pix);
    const QString sub = p.contains("444") || p.startsWith("gbr") || p.startsWith("rgb") ? QStringLiteral("4:4:4")
                        : p.contains("422")                                                ? QStringLiteral("4:2:2")
                                                                                           : QStringLiteral("4:2:0");
    const int bits = std::max(8, planar_luma_bits(pix));
    return QStringLiteral("%1 %2-bit").arg(sub).arg(bits);
}

// Reads a source's measured frames in order: one ffmpeg for a movie (8-bit RGB for an 8-bit movie, as the one-frame
// check's frames are; 16 bits for a deeper one), or the reader frame by frame.
class Reader {
public:
    Reader(const LiveSource& s, int step) : s_(s), step_(step) {}
    bool open(QString* why) {
        if (s_.movie.empty()) return bool(s_.read);
        auto ff = require_executable("ffmpeg");
        if (!ff) return *why = QString::fromStdString(ff.error().message), false;
        int w = s_.width, h = s_.height, bits = s_.bits;
        if (w <= 0 || h <= 0 || bits <= 0) {   // the streams only (a frames probe reads the whole movie)
            auto fp = require_executable("ffprobe");
            if (!fp) return *why = QString::fromStdString(fp.error().message), false;
            auto r = run_process({fp->string(), "-v", "error", "-select_streams", "v:0", "-show_streams", "-of", "json",
                                  s_.movie.string()});
            auto probe = r ? parse_video_probe(r->out) : Result<VideoProbe>(make_error(ErrorCode::IoError, "ffprobe failed"));
            if (!probe || probe->video_streams.empty()) return *why = QStringLiteral("ffprobe could not read the movie"), false;
            w = probe->video_streams.front().width, h = probe->video_streams.front().height;
            bits = std::max(8, planar_luma_bits(probe->video_streams.front().pix_fmt));
        }
        wide_ = bits > 8;
        std::vector<std::string> argv = {ff->string(), "-v", "error", "-nostdin", "-threads", "0", "-i", s_.movie.string(),
                                         "-map", "0:v:0"};
        if (step_ > 1) argv.insert(argv.end(), {"-vf", "select=not(mod(n\\," + std::to_string(step_) + "))"});
        argv.insert(argv.end(), {"-fps_mode", "passthrough", "-pix_fmt", wide_ ? "rgb48le" : "rgb24", "-f", "rawvideo", "pipe:1"});
        want_ = (std::max(1, s_.frames) + step_ - 1) / step_;
        if (wide_) {
            auto d = VideoDecoder::open_command(argv, w, h, 3, want_, {});
            if (!d) return *why = QString::fromStdString(d.error().message), false;
            dec_ = std::move(*d);
        } else {
            auto p = Process::start(argv, {});
            if (!p) return *why = QString::fromStdString(p.error().message), false;
            proc_ = std::move(*p);
        }
        w_ = w, h_ = h;
        return true;
    }
    QImage next(int* frame) {
        if (proc_) {
            if (got_ >= want_) return {};
            QImage img(w_, h_, QImage::Format_RGB888);
            for (int y = 0; y < h_; ++y)
                if (proc_->read(std::span<std::uint8_t>(img.scanLine(y), std::size_t(w_) * 3)) != std::size_t(w_) * 3) return {};
            *frame = got_++ * step_;
            return img;
        }
        if (dec_) {
            if (got_ >= want_) return {};
            auto f = dec_->next();
            if (!f) return {};
            *frame = got_++ * step_;
            QImage img(f->width, f->height, QImage::Format_RGB888);
            const int c = f->channels;
            for (int y = 0; y < f->height; ++y) {
                uchar* row = img.scanLine(y);
                const std::uint16_t* s = f->data.data() + std::size_t(y) * std::size_t(f->width) * std::size_t(c);
                for (int x = 0; x < f->width; ++x)
                    for (int k = 0; k < 3; ++k) row[x * 3 + k] = uchar((unsigned(s[x * c + k]) * 255u + 32767u) / 65535u);
            }
            return img;
        }
        const int i = got_++ * step_;
        if (i >= s_.frames) return {};
        *frame = i;
        return s_.read(i);
    }
    void interrupt() {
        if (dec_) dec_->interrupt();
        if (proc_) proc_->kill();
    }
    void close() {
        if (dec_) dec_->close();
        if (proc_) {
            proc_->kill();
            proc_->wait();
        }
    }

private:
    LiveSource s_;
    int step_ = 1, got_ = 0, want_ = 0, w_ = 0, h_ = 0;
    bool wide_ = false;
    std::unique_ptr<VideoDecoder> dec_;
    std::unique_ptr<Process> proc_;
};

// The codec's keyframes (from the packets' flags: nothing is decoded) and the file in words.
void probe_codec(const LiveSource& s, std::vector<int>* keys, QString* info, const std::function<void(const QString&)>& said) {
    if (s.movie.empty()) {
        *info = QStringLiteral("%1 frames, read one by one").arg(s.frames);
        return;
    }
    auto fp = require_executable("ffprobe");
    if (!fp) return;
    if (auto r = run_process({fp->string(), "-v", "error", "-select_streams", "v:0", "-show_streams", "-of", "json", s.movie.string()})) {
        if (auto probe = parse_video_probe(r->out); probe && !probe->video_streams.empty()) {
            const auto& v = probe->video_streams.front();
            std::error_code ec;
            const double bytes = double(fs::file_size(s.movie, ec));
            QStringList w{codec_words(v.codec_name), chroma_words(v.pix_fmt)};
            if (!ec && v.width > 0 && v.height > 0 && s.frames > 0)
                w << QStringLiteral("%1 bits a pixel").arg(bytes * 8.0 / (double(v.width) * v.height * s.frames), 0, 'f', 2);
            *info = w.join(QStringLiteral(" · "));
            if (said) said(*info);   // the file in words at once; the keyframes take a read of every packet
        }
    }
    auto r = run_process({fp->string(), "-v", "error", "-select_streams", "v:0", "-show_entries", "packet=pts_time,flags",
                          "-of", "csv=p=0", s.movie.string()});
    if (!r) return;
    std::vector<std::pair<double, bool>> pk;
    for (const QString& line : QString::fromStdString(r->out).split('\n', Qt::SkipEmptyParts)) {
        const auto f = line.trimmed().split(',');
        bool ok = false;
        const double t = f.value(0).toDouble(&ok);
        if (ok) pk.emplace_back(t, f.value(1).contains('K'));
    }
    if (pk.empty()) return;
    double t0 = pk.front().first;
    for (const auto& p : pk) t0 = std::min(t0, p.first);
    for (const auto& p : pk)
        if (p.second) keys->push_back(int(std::lround((p.first - t0) * s.fps)));
    std::sort(keys->begin(), keys->end());
    keys->erase(std::unique(keys->begin(), keys->end()), keys->end());
}

}  // namespace

int live_step(int frames) { return std::max(1, int(std::ceil(double(std::max(1, frames)) / kBars))); }

QString live_timecode(int f, double fps) {
    const int r = std::max(1, int(std::lround(fps)));
    f = std::max(0, f);
    return QStringLiteral("%1:%2:%3:%4")
        .arg(f / (r * 3600), 2, 10, QLatin1Char('0'))
        .arg(f / (r * 60) % 60, 2, 10, QLatin1Char('0'))
        .arg(f / r % 60, 2, 10, QLatin1Char('0'))
        .arg(f % r, 2, 10, QLatin1Char('0'));
}

LiveSample live_measure(const QImage& frame, int index) {
    LiveSample s;
    s.frame = index;
    if (frame.isNull()) return s;
    s.codes = frame.format() == QImage::Format_RGB888 ? frame : frame.convertToFormat(QImage::Format_RGB888);
    const int W = s.codes.width(), H = s.codes.height();
    const auto luma = scan_luma(s.codes);
    const BlockScan b = scan_blocks(luma.data(), W, H, W);
    s.shadow = b.clean + b.blocky;
    s.blocky = b.blocky;
    s.share = s.shadow > 0 ? b.blocky_share() : -1.0;

    // Each block's mean code: which step of the shadows it sits in.
    std::vector<float> mean(std::size_t(b.cols) * std::size_t(b.rows), 255.f);
    for (int by = 0; by < b.rows; ++by)
        for (int bx = 0; bx < b.cols; ++bx) {
            int sum = 0;
            for (int j = 0; j < kScanBlock; ++j) {
                const std::uint8_t* r = luma.data() + std::size_t(by * kScanBlock + j) * std::size_t(W) + std::size_t(bx * kScanBlock);
                for (int k = 0; k < kScanBlock; ++k) sum += r[k];
            }
            mean[std::size_t(b.index(bx, by))] = float(sum) / float(kScanBlock * kScanBlock);
        }
    auto band_of = [](float m) {
        int k = 0;
        while (k + 1 < kLiveTones && m >= float(kToneEdge[k + 1])) ++k;
        return k;
    };
    // The blocks' colours, tone by tone (each image holds every darker step too), and the share at each tone.
    QImage t(std::max(1, b.cols), std::max(1, b.rows), QImage::Format_ARGB32_Premultiplied);
    t.fill(Qt::transparent);
    std::array<int, kLiveTones> clean{}, blocky{};
    std::vector<std::vector<int>> at(kLiveTones);
    for (int i = 0; i < b.cols * b.rows; ++i) {
        if (b.kind[std::size_t(i)] == kBlockSkip) continue;
        const int k = band_of(mean[std::size_t(i)]);
        at[std::size_t(k)].push_back(i);
        ++(b.kind[std::size_t(i)] == kBlockBlocky ? blocky : clean)[std::size_t(k)];
    }
    for (int k = 0; k < kLiveTones; ++k) {
        for (int i : at[std::size_t(k)])
            reinterpret_cast<QRgb*>(t.scanLine(i / b.cols))[i % b.cols] = heat_rgb(b.ratio[std::size_t(i)]);
        s.tones[std::size_t(k)] = t.copy();
        const int n = clean[std::size_t(k)] + blocky[std::size_t(k)];
        s.bands[std::size_t(k)] = n >= 8 ? double(blocky[std::size_t(k)]) / n : -1.0;
    }

    // The block-grid scope: the mean step (lifted +3 stops) between neighbouring shadow pixels, at each place in a block.
    const auto L = lift_lut(kScanLiftEv);
    std::array<double, 8> sum{};
    std::array<long, 8> n{};
    for (int y = 0; y < H; ++y) {
        const std::uint8_t* r = luma.data() + std::size_t(y) * std::size_t(W);
        const std::uint8_t* d = y + 1 < H ? r + W : nullptr;
        for (int x = 0; x < W; ++x) {
            if (r[x] >= kScanShadowCode) continue;
            if (x + 1 < W && r[x + 1] < kScanShadowCode) sum[std::size_t(x % 8)] += std::abs(int(L[r[x + 1]]) - int(L[r[x]])), ++n[std::size_t(x % 8)];
            if (d && d[x] < kScanShadowCode) sum[std::size_t(y % 8)] += std::abs(int(L[d[x]]) - int(L[r[x]])), ++n[std::size_t(y % 8)];
        }
    }
    for (int p = 0; p < 8; ++p) s.phase[std::size_t(p)] = n[std::size_t(p)] ? sum[std::size_t(p)] / double(n[std::size_t(p)]) : 0.0;

    // The worst place: the blocky block with the most blocky blocks around it, x8, with the grid.
    int best = -1;
    double best_score = -1;
    for (int by = 0; by < b.rows; ++by)
        for (int bx = 0; bx < b.cols; ++bx) {
            double score = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int x = bx + dx, y = by + dy;
                    if (x < 0 || y < 0 || x >= b.cols || y >= b.rows) continue;
                    const auto i = std::size_t(b.index(x, y));
                    if (b.kind[i] == kBlockBlocky) score += std::min(4.f, b.ratio[i]);
                }
            if (b.kind[std::size_t(b.index(bx, by))] != kBlockSkip && score > best_score) best_score = score, best = b.index(bx, by);
        }
    if (best >= 0 && W >= 40 && H >= 40) {
        const int x0 = std::clamp((best % b.cols) * 8 - 16, 0, W - 40), y0 = std::clamp((best / b.cols) * 8 - 16, 0, H - 40);
        std::vector<int> v(1600);
        for (int y = 0; y < 40; ++y)
            for (int x = 0; x < 40; ++x) v[std::size_t(y * 40 + x)] = L[luma[std::size_t(y0 + y) * std::size_t(W) + std::size_t(x0 + x)]];
        std::vector<int> sorted = v;
        std::sort(sorted.begin(), sorted.end());
        const double lo = sorted[16], hi = std::max<double>(sorted[1583], lo + 8);
        QImage big(320, 320, QImage::Format_RGB888);
        for (int y = 0; y < 320; ++y) {
            uchar* o = big.scanLine(y);
            for (int x = 0; x < 320; ++x) {
                const int c = std::clamp(int((v[std::size_t((y / 8) * 40 + x / 8)] - lo) / (hi - lo) * 225 + 15), 0, 255);
                o[3 * x] = o[3 * x + 1] = o[3 * x + 2] = uchar(c);
            }
        }
        QPainter g(&big);
        g.setPen(QPen(kScan, 1));
        for (int k = 0; k <= 40; ++k) {
            if ((x0 + k) % 8 == 0) g.drawLine(k * 8, 0, k * 8, 320);
            if ((y0 + k) % 8 == 0) g.drawLine(0, k * 8, 320, k * 8);
        }
        s.loupe = big;
    }
    s.display = W > 1280 ? s.codes.scaledToWidth(1280, Qt::SmoothTransformation) : s.codes;
    return s;
}

// The clean minus the original, both lifted +3 stops, x20: teal brighter, amber darker.
static QImage diff_image(const QImage& before, const QImage& after) {
    if (before.isNull() || after.isNull()) return {};
    const QImage a = after.size() == before.size() ? after : after.scaled(before.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const auto L = lift_lut(3);
    QImage out(before.size(), QImage::Format_RGB888);
    for (int y = 0; y < before.height(); ++y) {
        const uchar* p = before.constScanLine(y);
        const uchar* q = a.constScanLine(y);
        uchar* o = out.scanLine(y);
        for (int x = 0; x < before.width(); ++x) {
            const int lb = L[std::clamp(int(std::lround(0.2126 * p[3 * x] + 0.7152 * p[3 * x + 1] + 0.0722 * p[3 * x + 2])), 0, 255)];
            const int la = L[std::clamp(int(std::lround(0.2126 * q[3 * x] + 0.7152 * q[3 * x + 1] + 0.0722 * q[3 * x + 2])), 0, 255)];
            const int d = la - lb;
            const double m = std::min(255, std::abs(d) * 20) / 255.0;
            const QColor& c = d > 0 ? kScan : kGold;
            o[3 * x] = uchar(c.red() * m), o[3 * x + 1] = uchar(c.green() * m), o[3 * x + 2] = uchar(c.blue() * m);
        }
    }
    return out;
}

// The worker: reads and measures ahead of the screen, at most kQueue frames.
struct LiveScanView::Worker {
    std::mutex mu;
    std::condition_variable cv;
    std::deque<std::shared_ptr<const LiveSample>> ready;
    bool finished = false, stop = false, probed = false;
    QString error, info;
    std::vector<int> keyframes;
    std::thread thread, probe;
    std::unique_ptr<Reader> a, b;
    LiveSource src;

    void run() {
        QString why;
        if (!a->open(&why) || (b && !b->open(&why))) {
            std::lock_guard lock(mu);
            error = why.isEmpty() ? QStringLiteral("The shot could not be read.") : why;
            finished = true;
            return;
        }
        for (;;) {
            {
                std::unique_lock lock(mu);
                cv.wait(lock, [this] { return stop || ready.size() < kQueue; });
                if (stop) break;
            }
            int fa = 0, fb = 0;
            const QImage ca = a->next(&fa);
            if (ca.isNull()) break;
            LiveSample s = live_measure(ca, fa);
            if (b) {   // Before | After: a is the original, b the cleaned copy; the sample is the cleaned one
                const QImage cb = b->next(&fb);
                if (cb.isNull()) break;
                LiveSample after = live_measure(cb, fb);
                after.before_share = s.share;
                after.before_codes = std::move(s.codes);
                after.before_display = std::move(s.display);
                after.before_tones = std::move(s.tones);
                after.before_phase = s.phase;
                after.before_loupe = std::move(s.loupe);
                after.diff = diff_image(after.before_display, after.display);
                s = std::move(after);
            }
            std::lock_guard lock(mu);
            if (stop) break;
            ready.push_back(std::make_shared<const LiveSample>(std::move(s)));
        }
        a->close();
        if (b) b->close();
        std::lock_guard lock(mu);
        finished = true;
    }
    void run_probe() {
        std::vector<int> k;
        QString in;
        probe_codec(src, &k, &in, [this](const QString& w) {
            std::lock_guard lock(mu);
            info = w;
        });
        std::lock_guard lock(mu);
        keyframes = std::move(k);
        info = in;
        probed = true;
    }
    void end() {
        {
            std::lock_guard lock(mu);
            stop = true;
        }
        cv.notify_all();
        a->interrupt();
        if (b) b->interrupt();
        if (thread.joinable()) thread.join();
        if (probe.joinable()) probe.join();
    }
};

// The block-grid scope: eight places in a block, the file's bars amber, the clean's green.
class LiveScope : public QWidget {
public:
    explicit LiveScope(QWidget* parent) : QWidget(parent) {
        setObjectName("liveScope");
        setMinimumHeight(86);
        setMaximumHeight(86);
    }
    std::array<double, 8> file{}, clean{};
    bool has_file = false, has_clean = false;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing, true);
        QFont f = font();
        f.setFamily(QStringLiteral("Geist Mono"));
        f.setPixelSize(10);
        g.setFont(f);
        const QRectF plot(2, 0, width() - 4, height() - 20);
        const double top = 2.4;
        const double slot = plot.width() / 8.0, gap = 8;
        for (int p = 0; p < 8; ++p) {
            const QRectF col(plot.left() + p * slot + gap / 2, plot.top(), slot - gap, plot.height());
            if (p == 7) g.fillRect(col, QColor(kGold.red(), kGold.green(), kGold.blue(), 26));
            else if (p == 3) g.fillRect(col, QColor(255, 255, 255, 10));
            const double w = col.width() * 0.4;
            if (has_file) {
                const double h = std::min(plot.height(), file[std::size_t(p)] / top * plot.height());
                g.fillRect(QRectF(col.left() + col.width() * 0.08, plot.bottom() - h, w, h), kGold);
            }
            if (has_clean) {
                const double h = std::min(plot.height(), clean[std::size_t(p)] / top * plot.height());
                g.fillRect(QRectF(col.right() - col.width() * 0.08 - w, plot.bottom() - h, w, h), kOk);
            }
            g.setPen(p == 7 ? kGoldText : p == 3 ? kInk2 : kInk4);
            g.drawText(QRectF(col.left(), plot.bottom() + 4, col.width(), 14), Qt::AlignCenter,
                       p == 7 ? QStringLiteral("8|1") : QStringLiteral("%1|%2").arg(p + 1).arg(p + 2));
        }
        g.setPen(kLine);
        g.drawLine(QPointF(plot.left(), plot.bottom()), QPointF(plot.right(), plot.bottom()));
    }
};

LiveScanView::LiveScanView(QWidget* parent) : QWidget(parent) {
    setObjectName("liveScan");
    setAttribute(Qt::WA_StyledBackground, true);
    setFocusPolicy(Qt::StrongFocus);
    setStyleSheet(themed(QString::fromUtf8(kLiveStyle)));
    fast_ = QSettings().value(QStringLiteral("pixelScan/liveFast"), false).toBool();
    blocks_ = QSettings().value(QStringLiteral("pixelScan/liveBlocks"), true).toBool();
    lift_ev_ = std::clamp(QSettings().value(QStringLiteral("pixelScan/liveLift"), 3).toInt(), 2, 4);

    auto seg_button = [](const QString& text, const QString& name, QWidget* parent) {
        auto* b = new QPushButton(text, parent);
        b->setObjectName(name);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };
    auto seg = [](const QString& name, QWidget* parent) {
        auto* w = new QWidget(parent);
        w->setObjectName(name);
        w->setAttribute(Qt::WA_StyledBackground, true);
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(2, 2, 2, 2);
        h->setSpacing(2);
        return w;
    };
    auto label = [](const QString& name, QWidget* parent, bool wrap = false) {
        auto* l = new QLabel(parent);
        l->setObjectName(name);
        l->setWordWrap(wrap);
        return l;
    };

    // The header: back, the title and the file in words, Real time | As fast as it can, the timecode.
    head_ = new QWidget(this);
    head_->setObjectName("liveScanHead");
    head_->setAttribute(Qt::WA_StyledBackground, true);
    auto* hh = new QHBoxLayout(head_);
    hh->setContentsMargins(14, 6, 16, 6);
    hh->setSpacing(14);
    back_ = new QPushButton(QStringLiteral("‹ Back"), head_);
    back_->setObjectName("liveBack");
    back_->setCursor(Qt::PointingHandCursor);
    back_->setToolTip(QStringLiteral("Back to the picture (Esc)"));
    connect(back_, &QPushButton::clicked, this, [this] {
        stop();
        if (closed) closed();
    });
    hh->addWidget(back_);
    hh->addStretch(1);
    auto* titles = new QWidget(head_);
    titles->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    titles->setMinimumWidth(120);
    auto* tv = new QVBoxLayout(titles);
    tv->setContentsMargins(0, 0, 0, 0);
    tv->setSpacing(0);
    head_title_ = label(QStringLiteral("liveHeadTitle"), titles);
    head_title_->setText(QStringLiteral("Compression QC"));
    head_title_->setAlignment(Qt::AlignCenter);
    head_sub_ = label(QStringLiteral("liveHeadSub"), titles);
    head_sub_->setAlignment(Qt::AlignCenter);
    tv->addWidget(head_title_);
    tv->addWidget(head_sub_);
    hh->addWidget(titles, 3);
    hh->addStretch(1);
    auto* speed = seg(QStringLiteral("liveSpeed"), head_);
    realtime_ = seg_button(QStringLiteral("Real time"), QStringLiteral("liveRealtime"), speed);
    realtime_->setToolTip(QStringLiteral("The shot plays through the check at its own speed"));
    fast_btn_ = seg_button(QStringLiteral("As fast as it can"), QStringLiteral("liveFast"), speed);
    fast_btn_->setToolTip(QStringLiteral("Each frame as soon as it is read (F)"));
    speed->layout()->addWidget(realtime_);
    speed->layout()->addWidget(fast_btn_);
    connect(realtime_, &QPushButton::clicked, this, [this] { set_fast(false); });
    connect(fast_btn_, &QPushButton::clicked, this, [this] { set_fast(true); });
    hh->addWidget(speed);
    auto* tcbox = new QWidget(head_);
    auto* tcv = new QVBoxLayout(tcbox);
    tcv->setContentsMargins(0, 0, 0, 0);
    tcv->setSpacing(0);
    tc_ = label(QStringLiteral("liveTc"), tcbox);
    tc_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    tc_frame_ = label(QStringLiteral("liveFrameNo"), tcbox);
    tc_frame_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    tcv->addWidget(tc_);
    tcv->addWidget(tc_frame_);
    tcbox->setMinimumWidth(140);
    hh->addWidget(tcbox);

    // The viewer's row: the views, Before | After, Blocks, the lift; the frame's pills on the right.
    auto* views = seg(QStringLiteral("liveViews"), this);
    const char* vids[4] = {"pic", "lift", "heat", "diff"};
    const char* vnames[4] = {"Picture", "Lifted", "Heat", "Difference"};
    for (int k = 0; k < 4; ++k) {
        view_btns_[std::size_t(k)] = seg_button(QString::fromLatin1(vnames[k]), QStringLiteral("liveView_%1").arg(vids[k]), views);
        views->layout()->addWidget(view_btns_[std::size_t(k)]);
        connect(view_btns_[std::size_t(k)], &QPushButton::clicked, this, [this, k] { set_view(View(k)); });
    }
    view_btns_[0]->setToolTip(QStringLiteral("The frame as the file has it (1)"));
    view_btns_[1]->setToolTip(QStringLiteral("Lifted through BT.1886, as a raised exposure or HDR shadows show it (2)"));
    view_btns_[2]->setToolTip(QStringLiteral("Each shadow block by how hard its edges step (3)"));
    view_btns_[3]->setToolTip(QStringLiteral("What the clean changed, x20; after a clean (4)"));
    side_seg_ = seg(QStringLiteral("liveSide"), this);
    side_before_ = seg_button(QStringLiteral("Before"), QStringLiteral("liveSideBefore"), side_seg_);
    side_after_btn_ = seg_button(QStringLiteral("After"), QStringLiteral("liveSideAfter"), side_seg_);
    side_seg_->layout()->addWidget(side_before_);
    side_seg_->layout()->addWidget(side_after_btn_);
    connect(side_before_, &QPushButton::clicked, this, [this] { show_side(false); });
    connect(side_after_btn_, &QPushButton::clicked, this, [this] { show_side(true); });
    side_seg_->hide();
    blocks_btn_ = new QPushButton(QStringLiteral("Blocks"), this);
    blocks_btn_->setObjectName("liveBlocks");
    blocks_btn_->setCheckable(true);
    blocks_btn_->setCursor(Qt::PointingHandCursor);
    blocks_btn_->setToolTip(QStringLiteral("The blocks' colours over the picture (B)"));
    {
        QPixmap sw(12, 12);
        sw.fill(Qt::transparent);
        QPainter g(&sw);
        QLinearGradient grad(0, 0, 12, 12);
        grad.setColorAt(0, kBlue);
        grad.setColorAt(0.5, kViolet);
        grad.setColorAt(1, kGold);
        g.setRenderHint(QPainter::Antialiasing, true);
        g.setBrush(grad);
        g.setPen(Qt::NoPen);
        g.drawRoundedRect(QRectF(0, 0, 12, 12), 3, 3);
        blocks_btn_->setIcon(QIcon(sw));
    }
    connect(blocks_btn_, &QPushButton::clicked, this, [this] { set_blocks(!blocks_); });
    lift_box_ = new QWidget(this);
    auto* lh = new QHBoxLayout(lift_box_);
    lh->setContentsMargins(0, 0, 0, 0);
    lh->setSpacing(6);
    auto* lt = label(QStringLiteral("liveRead"), lift_box_);
    lt->setText(QStringLiteral("Lift"));
    lift_down_ = new QPushButton(QStringLiteral("−"), lift_box_);
    lift_down_->setObjectName("liveLiftDown");
    lift_down_->setAccessibleName(QStringLiteral("Lift one stop less"));
    lift_up_ = new QPushButton(QStringLiteral("+"), lift_box_);
    lift_up_->setObjectName("liveLiftUp");
    lift_up_->setAccessibleName(QStringLiteral("Lift one stop more"));
    lift_label_ = label(QStringLiteral("liveLift"), lift_box_);
    lift_label_->setMinimumWidth(64);
    lift_label_->setAlignment(Qt::AlignCenter);
    lh->addWidget(lt);
    lh->addWidget(lift_down_);
    lh->addWidget(lift_label_);
    lh->addWidget(lift_up_);
    connect(lift_down_, &QPushButton::clicked, this, [this] { set_lift_ev(lift_ev_ - 1); });
    connect(lift_up_, &QPushButton::clicked, this, [this] { set_lift_ev(lift_ev_ + 1); });
    key_pill_ = label(QStringLiteral("liveKeyPill"), this);
    key_pill_->setText(QStringLiteral("◆ Keyframe (I)"));
    share_pill_ = label(QStringLiteral("liveSharePill"), this);

    // The right-hand panel: the verdict, the events, the scope, the actions.
    panel_ = new QScrollArea(this);
    panel_->setObjectName("liveScanPanel");
    panel_->setFrameShape(QFrame::NoFrame);
    panel_->setWidgetResizable(true);
    panel_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    panel_body_ = new QWidget(panel_);
    panel_body_->setObjectName("liveScanPanelBody");
    panel_body_->setAttribute(Qt::WA_StyledBackground, true);
    panel_->setWidget(panel_body_);
    auto* pv = new QVBoxLayout(panel_body_);
    pv->setContentsMargins(18, 16, 16, 16);
    pv->setSpacing(8);
    auto section = [&](const QString& text) {
        auto* l = label(QStringLiteral("liveSection"), panel_body_);
        l->setText(text);
        return l;
    };
    pv->addWidget(section(QStringLiteral("VERDICT")));
    verdict_ = label(QStringLiteral("liveTitle"), panel_body_);
    pv->addWidget(verdict_);
    progress_ = new QProgressBar(panel_body_);
    progress_->setObjectName("liveProgress");
    progress_->setTextVisible(false);
    progress_->setRange(0, 1000);
    pv->addWidget(progress_);
    read_row_ = new QWidget(panel_body_);
    auto* rr = new QHBoxLayout(read_row_);
    rr->setContentsMargins(0, 0, 0, 0);
    read_ = label(QStringLiteral("liveRead"), read_row_);
    elapsed_ = label(QStringLiteral("liveElapsed"), read_row_);
    elapsed_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    rr->addWidget(read_, 1);
    rr->addWidget(elapsed_);
    pv->addWidget(read_row_);
    say_ = label(QStringLiteral("liveSay"), panel_body_, true);
    pv->addWidget(say_);
    pv->addSpacing(6);
    pv->addWidget(section(QStringLiteral("EVENTS")));
    events_none_ = label(QStringLiteral("liveEventsNone"), panel_body_, true);
    events_none_->setText(QStringLiteral("None yet: an event is a stretch well above the rest of the shot (13 % and up)."));
    pv->addWidget(events_none_);
    events_box_ = new QWidget(panel_body_);
    events_box_->setObjectName("liveEvents");
    events_layout_ = new QVBoxLayout(events_box_);
    events_layout_->setContentsMargins(0, 0, 0, 0);
    events_layout_->setSpacing(4);
    pv->addWidget(events_box_);
    events_more_ = label(QStringLiteral("liveEventsMore"), panel_body_, true);
    events_more_->hide();
    pv->addWidget(events_more_);
    pv->addSpacing(6);
    auto* scope_head = new QHBoxLayout();
    scope_head->addWidget(section(QStringLiteral("BLOCK-GRID SCOPE")));
    scope_head->addStretch(1);
    auto* legend = label(QStringLiteral("liveScopeNote"), panel_body_);
    legend->setTextFormat(Qt::RichText);
    legend->setObjectName("liveScopeLegend");
    scope_head->addWidget(legend);
    pv->addLayout(scope_head);
    scope_ = new LiveScope(panel_body_);
    pv->addWidget(scope_);
    scope_note_ = label(QStringLiteral("liveScopeNote"), panel_body_, true);
    scope_note_->setTextFormat(Qt::RichText);
    pv->addWidget(scope_note_);
    pv->addStretch(1);
    note_ = label(QStringLiteral("liveNote"), panel_body_, true);
    pv->addWidget(note_);
    strength_ = new QPushButton(panel_body_);
    strength_->setObjectName("liveStrength");
    strength_->setToolTip(QStringLiteral("How hard Clean the shadows works"));
    strength_menu_ = new QMenu(strength_);
    {
        auto* group = new QActionGroup(strength_menu_);
        const char* ids[4] = {"auto", "light", "standard", "strong"};
        const char* names[4] = {"Auto", "Light", "Standard", "Strong"};
        for (int k = 0; k < 4; ++k) {
            auto* a = strength_menu_->addAction(QString::fromLatin1(names[k]));
            a->setObjectName(QStringLiteral("liveStrength_%1").arg(ids[k]));
            a->setCheckable(true);
            a->setData(QString::fromLatin1(ids[k]));
            group->addAction(a);
            const QString id = QString::fromLatin1(ids[k]);
            connect(a, &QAction::triggered, this, [this, id] {
                QSettings().setValue(QStringLiteral("clean/shadows"), id);
                sync_strength();
                if (strength_changed) strength_changed(id);
            });
        }
        strength_menu_->addSeparator();
        auto* motion = strength_menu_->addAction(QStringLiteral("Motion clean (the frames each side)"));
        motion->setObjectName("liveMotionClean");
        motion->setCheckable(true);
        connect(motion, &QAction::toggled, this, [](bool on) {
            QSettings().setValue(QStringLiteral("clean/motion"), on ? QStringLiteral("auto") : QStringLiteral("off"));
        });
    }
    strength_->setMenu(strength_menu_);
    auto* sr = new QHBoxLayout();
    sr->addWidget(strength_);
    sr->addStretch(1);
    pv->addLayout(sr);
    // The board's foot of the panel: Pause | Start again, then Export QC report | Clean the shadows.
    auto* br = new QHBoxLayout();
    br->setSpacing(8);
    pause_ = new QPushButton(QStringLiteral("Pause"), panel_body_);
    pause_->setObjectName("livePause");
    pause_->setToolTip(QStringLiteral("Pause or play the check (Space)"));
    connect(pause_, &QPushButton::clicked, this, [this] {
        if (done_) {
            stop();
            if (closed) closed();
            return;
        }
        set_paused(!paused_);
    });
    restart_ = new QPushButton(QStringLiteral("Start again"), panel_body_);
    restart_->setObjectName("liveRestart");
    restart_->setToolTip(QStringLiteral("Read the shot again from its first frame (Home)"));
    connect(restart_, &QPushButton::clicked, this, [this] { restart(); });
    br->addWidget(pause_, 1);
    br->addWidget(restart_, 1);
    pv->addLayout(br);
    auto* ar = new QHBoxLayout();
    ar->setSpacing(8);
    export_ = new QPushButton(QStringLiteral("Export QC report…"), panel_body_);
    export_->setObjectName("liveExport");
    export_->setToolTip(QStringLiteral("The verdict, the events and every frame read, as a CSV file"));
    connect(export_, &QPushButton::clicked, this, [this] {
        QString path;
        if (pick_report_path) path = pick_report_path();
        else {
            QString name = title_.isEmpty() ? QStringLiteral("shot") : title_;
            name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9 ._-]")), QStringLiteral("_"));
            const QString dir = QSettings().value(QStringLiteral("pixelScan/reportDir"),
                                                  QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString();
            path = QFileDialog::getSaveFileName(this, QStringLiteral("Export QC report"), dir + QStringLiteral("/") + name + QStringLiteral(" compression QC.csv"),
                                                QStringLiteral("CSV (*.csv)"));
            if (!path.isEmpty()) QSettings().setValue(QStringLiteral("pixelScan/reportDir"), QFileInfo(path).absolutePath());
        }
        if (!path.isEmpty()) export_report(path);
    });
    clean_ = new QPushButton(QStringLiteral("Clean the shadows"), panel_body_);
    clean_->setObjectName("liveClean");
    clean_->setToolTip(QStringLiteral("A 10-bit cleaned copy becomes the shot; the original is never changed"));
    connect(clean_, &QPushButton::clicked, this, [this] {
        if (compare_ && !cleaning_) {   // Before | After: Done
            stop();
            if (closed) closed();
            return;
        }
        if (cleaning_ || !clean_requested) return;
        set_paused(true);
        clean_requested();
    });
    ar->addWidget(export_, 1);
    ar->addWidget(clean_, 1);
    pv->addLayout(ar);
    for (QPushButton* b : {pause_, restart_, export_, clean_}) b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    stop_clean_ = new QPushButton(QStringLiteral("Stop cleaning"), panel_body_);
    stop_clean_->setObjectName("liveStopClean");
    connect(stop_clean_, &QPushButton::clicked, this, [this] {
        if (stop_requested) stop_requested();
    });
    stop_clean_->hide();
    pv->addWidget(stop_clean_);

    timer_ = new QTimer(this);
    timer_->setInterval(16);
    connect(timer_, &QTimer::timeout, this, [this] { tick(); });
    sync_strength();
    hide();
}

LiveScanView::~LiveScanView() { end_worker(); }

void LiveScanView::end_worker() {
    if (worker_) {
        worker_->end();
        worker_.reset();
    }
}

int LiveScanView::expected() const { return (std::max(1, frames_) + step_ - 1) / step_; }

void LiveScanView::start(const LiveSource& source, const QString& title) { begin(source, std::nullopt, title); }

void LiveScanView::start_compare(const LiveSource& before, const LiveSource& after, const QString& title,
                                 const QString& level) {
    level_ = level;
    begin(before, after, title);
}

void LiveScanView::begin(const LiveSource& a, const std::optional<LiveSource>& b, const QString& title) {
    end_worker();
    src_ = b ? *b : a;
    before_src_ = b ? std::optional<LiveSource>(a) : std::nullopt;
    title_ = title;
    compare_ = b.has_value();
    if (!compare_) level_.clear();
    side_after_ = true;
    frames_ = std::max(1, b ? std::min(a.frames, b->frames) : a.frames);
    fps_ = src_.fps > 0 ? src_.fps : 25.0;
    tc0_ = b ? std::max(a.timecode, b->timecode) : a.timecode;
    step_ = live_step(frames_);
    active_ = true, done_ = false, paused_ = false, waiting_ = true, cur_counted_ = false;
    error_.clear();
    info_.clear();
    keyframes_.clear();
    cur_.reset();
    sweep_ = 0;
    series_.clear(), before_series_.clear(), series_frames_.clear(), band_series_.clear(), events_.clear();
    focus_event_ = -1, focus_manual_ = false;
    if (view_ == View::Difference && !compare_) view_ = View::Lifted;
    auto w = std::make_shared<Worker>();
    w->a = std::make_unique<Reader>(a, step_);
    if (b) w->b = std::make_unique<Reader>(*b, step_);
    w->src = a;
    w->src.fps = fps_;
    w->src.frames = frames_;
    Worker* raw = w.get();
    w->thread = std::thread([raw] { raw->run(); });
    w->probe = std::thread([raw] { raw->run_probe(); });
    worker_ = w;
    back_->setText(QStringLiteral("‹ ") + (title.isEmpty() ? QStringLiteral("Back") : title.size() > 22 ? title.left(20) + QStringLiteral("…") : title));
    side_seg_->setVisible(compare_);
    head_title_->setText(compare_ ? QStringLiteral("Compression QC · Before | After") : QStringLiteral("Compression QC"));
    show();
    raise();
    setFocus();
    sync_panel();
    sync_events();
    place_children();
    last_ms_ = QDateTime::currentMSecsSinceEpoch();
    timer_->start();
}

void LiveScanView::stop() {
    active_ = false;
    timer_->stop();
    end_worker();
    hide();
}

void LiveScanView::restart() {
    if (!active_) return;
    const LiveSource a = src_;
    const std::optional<LiveSource> before = before_src_;
    const QString t = title_;
    if (compare_ && before) begin(*before, a, t);
    else begin(a, std::nullopt, t);
}

void LiveScanView::set_fast(bool on) {
    fast_ = on;
    QSettings().setValue(QStringLiteral("pixelScan/liveFast"), on);
    sync_panel();
}

void LiveScanView::set_paused(bool on) {
    if (done_) on = false;
    paused_ = on;
    last_ms_ = QDateTime::currentMSecsSinceEpoch();
    sync_panel();
}

void LiveScanView::show_side(bool after) {
    side_after_ = after;
    sync_panel();
    update();
}

void LiveScanView::set_cleaning(bool on) {
    cleaning_ = on;
    sync_panel();
}

void LiveScanView::set_view(View v) {
    if (v == View::Difference && !compare_) return;
    view_ = v;
    sync_panel();
    update();
}

void LiveScanView::set_blocks(bool on) {
    blocks_ = on;
    QSettings().setValue(QStringLiteral("pixelScan/liveBlocks"), on);
    sync_panel();
    update();
}

void LiveScanView::set_lift_ev(int ev) {
    lift_ev_ = std::clamp(ev, 2, 4);
    QSettings().setValue(QStringLiteral("pixelScan/liveLift"), lift_ev_);
    sync_panel();
    update();
}

int LiveScanView::tone() const {
    const bool following = focus_event_ < 0 || !focus_manual_;
    if (done_ || !following || !cur_) return kLiveTones - 1;
    return std::clamp(int(sweep_ * kLiveTones), 0, kLiveTones - 1);
}

void LiveScanView::focus_event(int k) {
    if (k < 0 || k >= int(events_.size()) || (k == focus_event_ && focus_manual_)) {
        focus_manual_ = false;
        if (!done_) focus_event_ = events_.empty() ? -1 : int(events_.size()) - 1;
    } else {
        focus_event_ = k;
        focus_manual_ = true;
    }
    sync_panel();
    sync_events();
    update();
}

const LiveSample* LiveScanView::shown() const {
    if (focus_event_ >= 0 && focus_event_ < int(events_.size()) && (focus_manual_ || done_))
        return events_[std::size_t(focus_event_)].sample.get();
    return cur_.get();
}

double LiveScanView::average() const {
    double sum = 0;
    int n = 0;
    for (double v : series_)
        if (v >= 0) sum += v, ++n;
    return n ? sum / n : 0.0;
}

double LiveScanView::before_average() const {
    double sum = 0;
    int n = 0;
    for (double v : before_series_)
        if (v >= 0) sum += v, ++n;
    return n ? sum / n : 0.0;
}

int LiveScanView::worst_frame() const {
    int w = -1;
    for (std::size_t k = 0; k < series_.size(); ++k)
        if (series_[k] >= 0 && (w < 0 || series_[k] > series_[std::size_t(w)])) w = int(k);
    return w < 0 ? -1 : series_frames_[std::size_t(w)];
}

double LiveScanView::worst_share() const {
    double w = -1;
    for (double v : series_) w = std::max(w, v);
    return w;
}

int LiveScanView::current_frame() const {
    const LiveSample* s = shown();
    return s ? s->frame : -1;
}

QImage LiveScanView::current_codes() const {
    const LiveSample* s = shown();
    if (!s) return {};
    if (compare_ && !side_after_) return s->before_codes.isNull() ? s->before_display : s->before_codes;
    return s->codes.isNull() ? s->display : s->codes;
}

bool LiveScanView::take_next() {
    if (!worker_) return false;
    std::shared_ptr<const LiveSample> next;
    bool finished = false;
    {
        std::lock_guard lock(worker_->mu);
        if (!worker_->ready.empty()) {
            next = std::move(worker_->ready.front());
            worker_->ready.pop_front();
        }
        finished = worker_->finished && worker_->ready.empty();
        if (!worker_->error.isEmpty()) error_ = worker_->error;
        if (info_.isEmpty() && !worker_->info.isEmpty()) info_ = worker_->info;
        if (worker_->probed && keyframes_.empty()) keyframes_ = worker_->keyframes;
    }
    if (next) {
        worker_->cv.notify_all();
        cur_ = std::move(next);
        sweep_ = 0;
        cur_counted_ = false;
        waiting_ = false;
        return true;
    }
    if (finished) {   // the shot is read and shown
        if (worker_->probe.joinable()) worker_->probe.join();
        {
            std::lock_guard lock(worker_->mu);
            keyframes_ = worker_->keyframes;
            if (!worker_->info.isEmpty()) info_ = worker_->info;
        }
        done_ = true, paused_ = false, waiting_ = false;
        timer_->stop();
        sweep_ = 1.0;
        end_worker();
        if (!focus_manual_ && !events_.empty()) {   // the result: the worst event on screen
            int w = 0;
            for (std::size_t k = 1; k < events_.size(); ++k)
                if (events_[k].peak > events_[std::size_t(w)].peak) w = int(k);
            focus_event_ = w;
        }
        sync_events();
    } else {
        waiting_ = true;
    }
    return false;
}

void LiveScanView::commit_current() {
    series_.push_back(cur_->share);
    before_series_.push_back(cur_->before_share);
    series_frames_.push_back(cur_->frame);
    band_series_.push_back(cur_->bands);
    cur_counted_ = true;
    update_events();
}

void LiveScanView::update_events() {
    // An event: a stretch of measured frames at 13 % and up; one low frame inside it does not end it.
    const std::size_t k = series_.size() - 1;
    const double v = series_[k];
    if (v < kMedium) return;
    const bool joins = !events_.empty() && k >= 1 &&
                       (events_.back().last == series_frames_[k - 1] || (k >= 2 && events_.back().last == series_frames_[k - 2]));
    auto snapshot = [this]() -> std::shared_ptr<const LiveSample> {
        if (int(events_.size()) < kKeepCodes) return cur_;
        auto s = std::make_shared<LiveSample>(*cur_);   // past kKeepCodes events: the views only, not the full frame
        s->codes = QImage(), s->before_codes = QImage();
        return s;
    };
    if (joins) {
        LiveEvent& e = events_.back();
        e.last = series_frames_[k];
        if (v > e.peak) e.peak = v, e.peak_frame = series_frames_[k], e.sample = snapshot();
        e.high = e.peak >= kHigh;
    } else {
        LiveEvent e;
        e.first = e.last = e.peak_frame = series_frames_[k];
        e.peak = v;
        e.high = v >= kHigh;
        e.sample = snapshot();
        events_.push_back(std::move(e));
        if (!focus_manual_) focus_event_ = int(events_.size()) - 1;
    }
    sync_events();
}

void LiveScanView::tick() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const double dt = std::clamp((now - last_ms_) / 1000.0, 0.0, 0.25);
    last_ms_ = now;
    if (!active_ || done_) return;
    if (paused_) return;
    if (!cur_ || sweep_ >= 1.0) {
        if (!take_next()) {
            sync_panel();
            update();
            return;
        }
        commit_current();   // a new frame: its darkest tones first, on screen for this tick
        sync_panel();
        update();
        return;
    }
    if (!cur_counted_) commit_current();
    // Real time: a measured frame stands for step frames of the shot, so its tones build over step / fps seconds.
    // As fast as it can: a quick build, and the next frame as soon as it is read.
    const double seconds = fast_ ? 0.06 : std::max(0.08, double(step_) / fps_);
    sweep_ = std::min(1.0, sweep_ + dt / seconds);
    sync_panel();
    update();
}

bool LiveScanView::wait_done(int ms) {
    QElapsedTimer t;
    t.start();
    while (active_ && !done_ && t.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        if (!done_) QThread::msleep(2);
    }
    return done_;
}

void LiveScanView::sync_strength() {
    const QString on = QSettings().value(QStringLiteral("clean/shadows"), QStringLiteral("auto")).toString();
    QString name = QStringLiteral("Auto");
    for (QAction* a : strength_menu_->actions()) {
        if (!a->data().isValid()) continue;
        a->setChecked(a->data().toString() == on);
        if (a->isChecked()) name = a->text();
    }
    if (auto* m = strength_menu_->findChild<QAction*>(QStringLiteral("liveMotionClean"))) {
        const QSignalBlocker block(m);
        m->setChecked(QSettings().value(QStringLiteral("clean/motion"), QStringLiteral("auto")).toString() != QLatin1String("off"));
    }
    strength_->setText(QStringLiteral("Strength: %1 ▾").arg(name));
}

void LiveScanView::sync_events() {
    // One row an event: its number, its timecode, high or medium (and keyframe), its peak.
    while (event_btns_.size() < events_.size()) {
        const int k = int(event_btns_.size());
        auto* b = new QPushButton(events_box_);
        b->setObjectName(QStringLiteral("liveEvent_%1").arg(k));
        b->setCursor(Qt::PointingHandCursor);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        b->setMinimumWidth(0);
        auto* row = new QHBoxLayout(b);
        row->setContentsMargins(12, 0, 12, 0);
        row->setSpacing(10);
        for (const char* part : {"liveEventBadge", "liveEventTc", "liveEventWhat", "liveEventPeak"}) {
            auto* l = new QLabel(b);
            l->setObjectName(QString::fromLatin1(part));
            l->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            if (QLatin1String(part) == QLatin1String("liveEventBadge")) {
                l->setFixedSize(20, 20);
                l->setAlignment(Qt::AlignCenter);
            }
            if (QLatin1String(part) == QLatin1String("liveEventPeak")) row->addStretch(1);
            row->addWidget(l);
        }
        connect(b, &QPushButton::clicked, this, [this, k] { focus_event(k); });
        events_layout_->addWidget(b);
        event_btns_.push_back(b);
    }
    std::vector<int> listed(events_.size());
    for (std::size_t k = 0; k < events_.size(); ++k) listed[k] = int(k);
    if (listed.size() > kListed) {   // the highest peaks (and the one on screen), in time order
        std::stable_sort(listed.begin(), listed.end(), [this](int a, int b) {
            if ((a == focus_event_) != (b == focus_event_)) return a == focus_event_;
            return events_[std::size_t(a)].peak > events_[std::size_t(b)].peak;
        });
        listed.resize(kListed);
        std::sort(listed.begin(), listed.end());
    }
    for (std::size_t k = 0; k < event_btns_.size(); ++k) {
        QPushButton* b = event_btns_[k];
        if (k >= events_.size() || std::find(listed.begin(), listed.end(), int(k)) == listed.end()) {
            b->hide();
            continue;
        }
        LiveEvent& e = events_[k];
        e.keyframe = false;
        for (int key : keyframes_)
            if (key >= e.first - step_ && key <= e.last + step_) e.keyframe = true;
        const QString what = (e.high ? QStringLiteral("High") : QStringLiteral("Medium")) + (e.keyframe ? QStringLiteral(" · keyframe") : QString());
        const QColor ink = e.high ? kRedText : kGoldText;
        auto* badge = b->findChild<QLabel*>(QStringLiteral("liveEventBadge"));
        badge->setText(QString::number(k + 1));
        badge->setStyleSheet(QStringLiteral("background: %1; color: %2; border-radius: 10px; font-family: \"Geist\"; font-size: 11px; font-weight: 700;")
                                 .arg((e.high ? kRed : kGold).name(), kBg.name()));
        b->findChild<QLabel*>(QStringLiteral("liveEventTc"))->setText(live_timecode(tc0_ + e.first, fps_));
        b->findChild<QLabel*>(QStringLiteral("liveEventWhat"))->setText(what);
        auto* peak = b->findChild<QLabel*>(QStringLiteral("liveEventPeak"));
        peak->setText(pct(e.peak, 1));
        peak->setStyleSheet(QStringLiteral("color: %1;").arg(ink.name()));
        b->setAccessibleName(QStringLiteral("Event %1, %2, %3, %4").arg(k + 1).arg(live_timecode(tc0_ + e.first, fps_), what, pct(e.peak, 1)));
        b->setToolTip(QStringLiteral("Frames %1–%2, the worst %3 at frame %4. Click to stay on it; click again to follow the read.")
                          .arg(e.first + 1).arg(e.last + 1).arg(pct(e.peak, 1)).arg(e.peak_frame + 1));
        const bool on = int(k) == focus_event_;
        if (b->property("on").toBool() != on) {
            b->setProperty("on", on);
            b->style()->unpolish(b);
            b->style()->polish(b);
        }
        b->show();
    }
    events_more_->setVisible(events_.size() > kListed);
    events_more_->setText(QStringLiteral("%1 more in the QC report and on the lane.").arg(int(events_.size()) - int(kListed)));
    events_none_->setVisible(events_.empty());
    if (done_ && events_.empty()) events_none_->setText(QStringLiteral("None: no stretch of the shot stands above the rest."));
}

void LiveScanView::sync_panel() {
    realtime_->setChecked(!fast_);
    fast_btn_->setChecked(fast_);
    side_before_->setChecked(compare_ && !side_after_);
    side_after_btn_->setChecked(compare_ && side_after_);
    for (int k = 0; k < 4; ++k) view_btns_[std::size_t(k)]->setChecked(int(view_) == k);
    view_btns_[3]->setEnabled(compare_);
    if (blocks_btn_->property("on").toBool() != blocks_ || !blocks_btn_->property("on").isValid()) {
        blocks_btn_->setProperty("on", blocks_);
        blocks_btn_->style()->unpolish(blocks_btn_);
        blocks_btn_->style()->polish(blocks_btn_);
    }
    blocks_btn_->setChecked(blocks_);
    lift_box_->setVisible(view_ == View::Lifted);
    lift_label_->setText(QStringLiteral("+%1 stops").arg(lift_ev_));
    lift_down_->setEnabled(lift_ev_ > 2);
    lift_up_->setEnabled(lift_ev_ < 4);

    const int n = measured(), total = expected();
    const double avg = average();
    const bool any = std::any_of(series_.begin(), series_.end(), [](double v) { return v >= 0; });
    const LiveSample* s = shown();
    const int frame = cur_ ? cur_->frame : 0;
    head_sub_full_ = (info_.isEmpty() ? QString() : (compare_ ? QStringLiteral("Original: ") : QString()) + info_ + QStringLiteral(" · ")) +
                     QStringLiteral("%1 frames at %2 fps · %3").arg(frames_).arg(fps_, 0, 'g', 4)
                         .arg(step_ == 1 ? QStringLiteral("every frame read") : QStringLiteral("every %1th frame read").arg(step_));
    tc_->setText(live_timecode(tc0_ + (s ? s->frame : 0), fps_));
    tc_frame_->setText(QStringLiteral("frame %1 of %2").arg(s ? s->frame + 1 : 0).arg(frames_));
    bool key = false;
    if (s)
        for (int k : keyframes_)
            if (std::abs(k - s->frame) < std::max(1, step_)) key = true;
    key_wanted_ = key;
    const double share = s ? (compare_ && !side_after_ ? s->before_share : s->share) : -1;
    share_wanted_ = share >= 0;
    share_pill_->setText(QStringLiteral("%1 blocky · %2").arg(pct(share, 1), share >= kHigh ? QStringLiteral("High") : share >= kMedium ? QStringLiteral("Medium") : QStringLiteral("Low")));
    share_ink_ = share >= kHigh ? kRedText : share >= kMedium ? kGoldText : kInk2;
    share_pill_->setStyleSheet(QStringLiteral("color: %1;").arg(share_ink_.name()));

    // The verdict.
    QString verdict, say;
    QColor ink = kInk;
    const int high = int(std::count_if(events_.begin(), events_.end(), [](const LiveEvent& e) { return e.high; }));
    const int medium = int(events_.size()) - high;
    auto events_words = [&] {
        if (events_.empty()) return QStringLiteral("No events.");
        QStringList w;
        if (high) w << QStringLiteral("%1 high").arg(high);
        if (medium) w << QStringLiteral("%1 medium").arg(medium);
        return QStringLiteral("%1 %2: %3.").arg(events_.size()).arg(events_.size() == 1 ? QStringLiteral("event") : QStringLiteral("events"), w.join(QStringLiteral(", ")));
    };
    if (!error_.isEmpty() && n == 0) {
        verdict = QStringLiteral("Could not read the shot");
        say = error_;
        ink = kRedText;
    } else if (!done_) {
        verdict = QStringLiteral("Analysing…");
        say = n == 0 ? QStringLiteral("Opening the shot.") : events_.empty() ? QStringLiteral("No events so far.") : events_words().chopped(1) + QStringLiteral(" so far.");
    } else if (compare_) {
        verdict = QStringLiteral("Shadows cleaned");
        ink = kOk;
        say = QStringLiteral("Blocky shadow blocks fell from %1 to %2 across the shot.").arg(pct(before_average()), pct(avg));
    } else {
        verdict = avg >= kOffer ? QStringLiteral("Needs a clean") : QStringLiteral("Clean enough");
        ink = avg >= kOffer ? kGoldText : kOk;
        QStringList keys;
        for (const auto& e : events_)
            if (e.keyframe && e.high) keys << pct(e.peak);
        say = QStringLiteral("%1 of shadow blocks are blocky across the shot").arg(any ? pct(avg) : QStringLiteral("None"));
        if (!keys.isEmpty()) say += QStringLiteral(", with peaks on the keyframes (%1)").arg(keys.join(QStringLiteral(" and ")));
        say += QStringLiteral(".");
    }
    verdict_->setText(verdict);
    verdict_->setStyleSheet(QStringLiteral("color: %1;").arg(ink.name()));
    say_->setText(say);
    progress_->setVisible(!done_);
    read_row_->setVisible(!done_);
    progress_->setValue(total > 0 ? int(std::lround(std::min(1.0, (std::max(0, n - 1) + (cur_ ? sweep_ : 0.0)) / total) * 1000)) : 0);
    if (waiting_ && n == 0) read_->setText(QStringLiteral("Opening the shot…"));
    else read_->setText(QStringLiteral("Frame %1 of %2").arg(frame + 1).arg(frames_));
    elapsed_->setText(QStringLiteral("%1 of %2").arg(clock((frame + 1) / fps_), clock(frames_ / fps_)));
    pause_->setText(done_ ? QStringLiteral("Done") : paused_ ? QStringLiteral("Play") : QStringLiteral("Pause"));
    pause_->setVisible(!(done_ && compare_));   // after a clean, the blue Done is the one way out
    restart_->setEnabled(n > 0 || done_);

    // The scope and its numbers.
    if (auto* legend = panel_body_->findChild<QLabel*>(QStringLiteral("liveScopeLegend")))
        legend->setText(compare_ ? QStringLiteral("<span style='color:%1'>■</span> file &nbsp;<span style='color:%2'>■</span> cleaned").arg(kGold.name(), kOk.name())
                                 : QStringLiteral("<span style='color:%1'>■</span> file").arg(kGold.name()));
    auto* sc = static_cast<LiveScope*>(scope_);
    sc->has_file = s != nullptr;
    sc->has_clean = s && compare_;
    if (s) {
        sc->file = compare_ ? s->before_phase : s->phase;
        sc->clean = s->phase;
    }
    sc->update();
    auto grid = [](const std::array<double, 8>& p) {
        double in = 0;
        for (int k = 0; k < 7; ++k) in += p[std::size_t(k)];
        in /= 7.0;
        return in > 0 ? p[7] / in : 0.0;
    };
    if (s) {
        // Minimal: one line on the page, the explanation on hover.
        QString t = QStringLiteral("Block edge <b style='color:%1'>%2×</b> the inside").arg(kGoldText.name()).arg(grid(compare_ ? s->before_phase : s->phase), 0, 'f', 2);
        if (compare_) t += QStringLiteral(" → <b style='color:%1'>%2×</b> after the clean").arg(kOk.name()).arg(grid(s->phase), 0, 'f', 2);
        scope_note_->setText(t);
        const QString why = QStringLiteral("The average step between neighbouring shadow pixels at each place in an 8-pixel block, lifted +3 stops. "
                                           "A clean picture is flat; a spike at the block edge (8|1) is the codec's grid. "
                                           "H.264 and HEVC also code in 4 × 4 blocks: a step at 4|5 is that.");
        scope_note_->setToolTip(why);
        scope_->setToolTip(why);
    } else {
        scope_note_->setText(QStringLiteral("The scope shows the frame on screen once it is read."));
    }

    // The note and the card.
    note_->setText(compare_ ? QStringLiteral("Level: %1 · the original is unchanged").arg(level_.isEmpty() ? QStringLiteral("cleaned") : level_) : QString());
    note_->setVisible(compare_);
    strength_->setToolTip(QStringLiteral("How hard Clean the shadows works. Auto picks it from the file's bitrate, codec and lifted shadows. "
                                         "The clean is a 10-bit copy; the original is never changed."));
    strength_->setVisible(!compare_);
    const bool ready = !cleaning_ && (compare_ || (done_ && avg >= kOffer));
    clean_->setText(cleaning_ ? QStringLiteral("Cleaning…") : compare_ ? QStringLiteral("Done") : QStringLiteral("Clean the shadows"));
    clean_->setEnabled(!cleaning_ && (compare_ || any || done_));
    if (clean_->property("ready").toBool() != ready || !clean_->property("ready").isValid()) {
        clean_->setProperty("ready", ready);
        clean_->style()->unpolish(clean_);
        clean_->style()->polish(clean_);
    }
    export_->setEnabled(done_);
    stop_clean_->setVisible(cleaning_ && bool(stop_requested));
    place_children();
}

QRectF LiveScanView::tool_rect() const {
    const double pw = panel_ ? panel_->width() : 360;
    const double top = head_ ? head_->height() : 52;
    return QRectF(20, top + 10, std::max(100.0, width() - pw - 40), 32);
}

QRectF LiveScanView::lane_rect() const {
    const double pw = panel_ ? panel_->width() : 360;
    return QRectF(20, height() - 14 - 176, std::max(100.0, width() - pw - 40), 176);
}

QRectF LiveScanView::picture_rect() const {
    const QRectF t = tool_rect();
    const QRectF lane = lane_rect();
    const QRectF area(t.left(), t.bottom() + 10, t.width(), std::max(10.0, lane.top() - 12 - t.bottom() - 10));
    QSizeF s(16, 9);
    if (const LiveSample* x = shown(); x && !x->display.isNull()) s = x->display.size();
    s.scale(area.size(), Qt::KeepAspectRatio);
    return QRectF(area.left() + (area.width() - s.width()) / 2, area.top() + (area.height() - s.height()) / 2, s.width(), s.height());
}

double LiveScanView::scale_top() const { return 0.30; }

void LiveScanView::place_children() {
    if (head_->layout()) head_->layout()->activate();
    if (const int room = head_sub_->parentWidget()->width(); head_sub_full_ != head_sub_->toolTip() || room != head_sub_w_) {
        head_sub_w_ = room;
        head_sub_->setToolTip(head_sub_full_);
        head_sub_->setText(head_sub_->fontMetrics().elidedText(head_sub_full_, Qt::ElideRight, std::max(40, room)));
    }
    const int pw = std::clamp(width() * 27 / 100, 320, 380);
    head_->setGeometry(0, 0, width(), 52);
    panel_->setGeometry(width() - pw, head_->height(), pw, height() - head_->height());
    // The viewer's row.
    const QRectF t = tool_rect();
    int x = int(t.left());
    const int y = int(t.top());
    auto place = [&](QWidget* w, int gap = 10) {
        if (!w->isVisibleTo(this)) return;
        w->adjustSize();
        w->move(x, y + (int(t.height()) - w->height()) / 2);
        x += w->width() + gap;
    };
    place(findChild<QWidget*>(QStringLiteral("liveViews")));
    place(side_seg_);
    place(blocks_btn_);
    place(lift_box_);
    int r = int(t.right());
    auto place_right = [&](QWidget* w) {
        if (!w->isVisibleTo(this)) return;
        w->adjustSize();
        r -= w->width();
        w->move(r, y + (int(t.height()) - w->height()) / 2);
        r -= 8;
    };
    // the frame's tags: right of the row when they fit, else drawn on the picture under its frame tag
    const bool want_key = key_wanted_, want_share = share_wanted_;
    key_pill_->setVisible(want_key);
    share_pill_->setVisible(want_share);
    share_pill_->adjustSize();
    key_pill_->adjustSize();
    const int need = (want_share ? share_pill_->width() + 8 : 0) + (want_key ? key_pill_->width() + 8 : 0);
    tags_on_picture_ = need > 0 && r - need < x;
    if (tags_on_picture_) {
        key_pill_->hide();
        share_pill_->hide();
        return;
    }
    place_right(share_pill_);
    place_right(key_pill_);
}

void LiveScanView::resizeEvent(QResizeEvent*) { place_children(); }

QImage LiveScanView::base_image() const {
    const LiveSample* s = shown();
    if (!s) return {};
    const bool before = compare_ && !side_after_;
    const QImage& d = before ? s->before_display : s->display;
    switch (view_) {
    case View::Picture:
        return d;
    case View::Difference:
        return s->diff.isNull() ? d : s->diff;
    case View::Heat:
    case View::Lifted: {
        const int ev = view_ == View::Heat ? 3 : lift_ev_;
        const bool heat = view_ == View::Heat;
        if (lifted_key_ != static_cast<const void*>(&d) || lifted_key_ev_ != (heat ? -ev : ev) || lifted_key_before_ != before) {
            lifted_cache_ = heat ? heat_plate(d) : lift_image(d, ev);
            lifted_key_ = &d, lifted_key_ev_ = heat ? -ev : ev, lifted_key_before_ = before;
        }
        return lifted_cache_;
    }
    }
    return d;
}

void LiveScanView::paint_picture(QPainter& g) {
    const QRectF pr = picture_rect();
    const LiveSample* s = shown();
    QFont f = font();
    f.setFamily(QStringLiteral("Geist"));
    g.save();
    QPainterPath clip;
    clip.addRoundedRect(pr, 8, 8);
    g.setClipPath(clip);
    g.fillRect(pr, Qt::black);
    if (!s) {
        g.setPen(kInk4);
        f.setPixelSize(14);
        g.setFont(f);
        g.drawText(pr, Qt::AlignCenter, !error_.isEmpty() ? QStringLiteral("The shot could not be read.") : QStringLiteral("Reading the first frame…"));
        g.restore();
        return;
    }
    g.setRenderHint(QPainter::SmoothPixmapTransform, true);
    g.drawImage(pr, base_image());
    const bool before = compare_ && !side_after_;
    const int t = tone();
    const bool overlay = (blocks_ && (view_ == View::Picture || view_ == View::Lifted)) || view_ == View::Heat;
    const QImage& map = (before ? s->before_tones : s->tones)[std::size_t(t)];
    if (overlay && !map.isNull()) {
        g.setRenderHint(QPainter::SmoothPixmapTransform, false);
        const QImage& d = before ? s->before_display : s->display;
        const QImage& full = before ? s->before_codes : s->codes;
        const double fw = !full.isNull() ? full.width() : d.width() * 1.0, fh = !full.isNull() ? full.height() : d.height() * 1.0;
        // one pixel a whole 8 x 8 block of the full frame
        const double sx = full.isNull() && d.width() >= 1280 ? 1920.0 / d.width() : 1.0;
        const QRectF mr(pr.left(), pr.top(), pr.width() * (map.width() * 8.0 / (fw * sx)), pr.height() * (map.height() * 8.0 / (fh * sx)));
        g.drawImage(mr, map);
    }
    g.restore();

    // Tags: the tracker (reading frame, six steps, the codes), the frame shown, the caption, the key, the magnifier.
    auto pill = [&](const QRectF& r) {
        g.setPen(Qt::NoPen);
        g.setBrush(QColor(0, 0, 0, 166));
        g.drawRoundedRect(r, 10, 10);
    };
    f.setPixelSize(11);
    f.setWeight(QFont::Normal);
    g.setFont(f);
    const QFontMetricsF m(f);
    if (!done_ && cur_) {
        const QString a = (paused_ ? QStringLiteral("paused at frame %1") : QStringLiteral("reading frame %1")).arg(cur_->frame + 1);
        const QString b = QStringLiteral("codes ") + QString::fromUtf8(kToneName[t]);
        const double w = m.horizontalAdvance(a) + 6 * 25 + m.horizontalAdvance(b) + 40;
        const QRectF r(pr.left() + 12, pr.top() + 12, w, 24);
        pill(r);
        g.setPen(kInk2);
        double x = r.left() + 10;
        g.drawText(QRectF(x, r.top(), m.horizontalAdvance(a) + 2, r.height()), Qt::AlignVCenter, a);
        x += m.horizontalAdvance(a) + 10;
        for (int k = 0; k < kLiveTones; ++k) {
            g.setPen(Qt::NoPen);
            g.setBrush(k < t ? kIndigo : k == t ? kInk : kLine);
            g.drawRoundedRect(QRectF(x, r.center().y() - 4, 22, 8), 2, 2);
            x += 25;
        }
        g.setPen(kInk2);
        g.drawText(QRectF(x + 4, r.top(), m.horizontalAdvance(b) + 4, r.height()), Qt::AlignVCenter, b);
    }
    {
        QFont mf = f;
        mf.setFamily(QStringLiteral("Geist Mono"));
        mf.setPixelSize(12);
        g.setFont(mf);
        const QString a = QStringLiteral("frame %1").arg(s->frame + 1) + (compare_ ? (before ? QStringLiteral(" · before") : QStringLiteral(" · after")) : QString());
        const double w = QFontMetricsF(mf).horizontalAdvance(a) + 20;
        const QRectF r(pr.right() - 12 - w, pr.top() + 12, w, 24);
        pill(r);
        g.setPen(kInk);
        g.drawText(r, Qt::AlignCenter, a);
        if (tags_on_picture_) {
            double ty = r.bottom() + 6;
            g.setFont(f);
            for (QLabel* tag : {key_pill_, share_pill_}) {
                if (tag == key_pill_ && !key_wanted_) continue;
                if (tag == share_pill_ && !share_wanted_) continue;
                const double tw = m.horizontalAdvance(tag->text()) + 20;
                const QRectF tr(pr.right() - 12 - tw, ty, tw, 22);
                g.setPen(Qt::NoPen);
                g.setBrush(tag == key_pill_ ? kScan : QColor(0, 0, 0, 166));
                g.drawRoundedRect(tr, 11, 11);
                g.setPen(tag == key_pill_ ? kBg : share_ink_);
                g.drawText(tr, Qt::AlignCenter, tag->text());
                ty += 28;
            }
        }
        g.setFont(f);
    }
    // the magnifier
    QRectF lr;
    const QImage& loupe = before ? s->before_loupe : s->loupe;
    if (!loupe.isNull() && pr.height() > 260) {
        const double side = std::min(150.0, pr.height() * 0.32);
        const QString cap = QStringLiteral("Worst place · ×8 · 8 × 8 grid");
        const double fw = std::max(side, m.horizontalAdvance(cap) + 2);
        lr = QRectF(pr.right() - 12 - fw - 16, pr.bottom() - 12 - side - 34, fw + 16, side + 34);
        pill(lr);
        g.setRenderHint(QPainter::SmoothPixmapTransform, false);
        g.drawImage(QRectF(lr.left() + 8 + (fw - side) / 2, lr.top() + 8, side, side), loupe);
        g.setPen(kInk2);
        g.drawText(QRectF(lr.left() + 8, lr.bottom() - 24, fw, 18), Qt::AlignLeft | Qt::AlignVCenter, cap);
    }
    // the colour key: bottom right beside the magnifier, as the board has it, when the caption keeps 300 px; else top left
    double key_left = 0;
    if (overlay) {
        const std::array<std::pair<QColor, QString>, 4> keys = {{{kBlue, QStringLiteral("clean")}, {kViolet, QStringLiteral("nearly")},
                                                                 {kGold, QStringLiteral("blocky")}, {kRed, QStringLiteral("very")}}};
        double w = 20;
        for (const auto& k : keys) w += 14 + m.horizontalAdvance(k.second) + 10;
        const double right = lr.isNull() ? pr.right() - 12 : lr.left() - 10;
        const bool beside = right - w - 10 - (pr.left() + 12) >= 300;
        const QRectF r = beside ? QRectF(right - w, pr.bottom() - 12 - 24, w, 24)
                                : QRectF(pr.left() + 12, pr.top() + (!done_ && cur_ ? 44 : 12), w, 24);
        if (beside) key_left = r.left();
        pill(r);
        double x = r.left() + 10;
        for (const auto& k : keys) {
            g.setPen(Qt::NoPen);
            g.setBrush(k.first);
            g.drawRoundedRect(QRectF(x, r.center().y() - 5, 10, 10), 2, 2);
            x += 14;
            g.setPen(kInk2);
            g.drawText(QRectF(x, r.top(), m.horizontalAdvance(k.second) + 2, r.height()), Qt::AlignVCenter, k.second);
            x += m.horizontalAdvance(k.second) + 10;
        }
    }
    // the caption
    {
        QString c;
        switch (view_) {
        case View::Picture: c = QStringLiteral("The frame as the file has it: the blocks hide in the black until the exposure is raised."); break;
        case View::Lifted: c = QStringLiteral("Lifted +%1 stops through BT.1886, as a raised exposure or HDR shadows show it.").arg(lift_ev_); break;
        case View::Heat: c = QStringLiteral("Each shadow block by how hard its edges step against its inside."); break;
        case View::Difference: c = QStringLiteral("The clean minus the file, both lifted +3 stops, ×20: teal where the clean is brighter, amber where it is darker."); break;
        }
        if (blocks_ && (view_ == View::Picture || view_ == View::Lifted)) c += QStringLiteral(" Each shadow block coloured by how hard its edges step.");
        const double room = (key_left > 0 ? key_left - 10 + 12 : lr.isNull() ? pr.right() : lr.left()) - 12 - (pr.left() + 12);
        const double w = std::min(440.0, room);
        if (w < 160) return;
        const QRectF text = m.boundingRect(QRectF(0, 0, w - 22, 200), Qt::TextWordWrap, c);
        const QRectF r(pr.left() + 12, pr.bottom() - 12 - text.height() - 14, w, text.height() + 14);
        pill(r);
        g.setPen(kInk2);
        g.drawText(r.adjusted(11, 7, -11, -7), Qt::TextWordWrap, c);
    }
}

void LiveScanView::paint_lane(QPainter& g) {
    const QRectF lane = lane_rect();
    g.setPen(Qt::NoPen);
    g.setBrush(kCard);
    g.drawRoundedRect(lane, 12, 12);
    QFont f = font();
    f.setFamily(QStringLiteral("Geist"));
    f.setPixelSize(11);
    f.setWeight(QFont::DemiBold);
    g.setFont(f);
    const QRectF in = lane.adjusted(14, 10, -14, -12);
    g.setPen(kInk4);
    g.drawText(QRectF(in.left(), in.top(), 120, 14), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("QC LANE"));
    f.setWeight(QFont::Normal);
    g.setFont(f);
    const QFontMetricsF m(f);
    {   // the legend, right
        const std::array<std::pair<QColor, QString>, 3> keys = {{{kRed, QStringLiteral("high ≥ 20%")}, {kGold, QStringLiteral("medium 13–20%")}, {kLow, QStringLiteral("low")}}};
        QString tail = QStringLiteral("◆ keyframe   strip: tones, darkest at the bottom");
        double x = in.right() - m.horizontalAdvance(tail);
        g.setPen(kInk4);
        g.drawText(QRectF(x, in.top(), m.horizontalAdvance(tail) + 2, 14), Qt::AlignVCenter, tail);
        for (auto it = keys.rbegin(); it != keys.rend(); ++it) {
            x -= 14 + m.horizontalAdvance(it->second);
            g.setPen(Qt::NoPen);
            g.setBrush(it->first);
            g.drawRoundedRect(QRectF(x, in.top() + 3, 8, 8), 2, 2);
            g.setPen(kInk4);
            g.drawText(QRectF(x + 12, in.top(), m.horizontalAdvance(it->second) + 2, 14), Qt::AlignVCenter, it->second);
        }
    }
    const int total = std::max(1, expected());
    const double slot = in.width() / total;
    auto x_of_frame = [&](double frame) { return in.left() + (frame / std::max(1, frames_ - 1)) * in.width(); };
    // the ruler
    QFont mf = f;
    mf.setFamily(QStringLiteral("Geist Mono"));
    mf.setPixelSize(10);
    g.setFont(mf);
    g.setPen(kInk4);
    const double ry = in.top() + 18;
    const double secs = frames_ / fps_;
    const double label_w = QFontMetricsF(mf).horizontalAdvance(QStringLiteral("00:00:00:00")) + 18;
    double every = 1;
    for (double e : {1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0, 1800.0, 3600.0}) {
        every = e;
        if (secs <= 0 || in.width() * e / secs >= label_w) break;
    }
    for (double t = 0; t <= secs + 0.01; t += every) {
        if (t > 0 && t + 0.01 < secs && (secs - t) * in.width() / std::max(1e-6, secs) < label_w) continue;   // not over the end
        const double x = x_of_frame(t * fps_);
        const QString tc = live_timecode(tc0_ + int(std::lround(t * fps_)), fps_);
        const double w = QFontMetricsF(mf).horizontalAdvance(tc);
        const double lx = t == 0 ? x : x + w > in.right() ? x - w : x - w / 2;
        g.drawText(QRectF(lx, ry, w + 2, 12), Qt::AlignVCenter, tc);
    }
    // the bars
    const QRectF bars(in.left(), ry + 16, in.width(), 44);
    for (int k = 0; k < total; ++k) {
        const double x = bars.left() + k * slot + 1;
        const double w = std::max(1.0, slot - 2);
        if (k >= measured()) {
            g.fillRect(QRectF(x, bars.bottom() - 2, w, 2), kEmpty);
            continue;
        }
        if (compare_ && before_series_[std::size_t(k)] >= 0) {
            const double h = std::max(2.0, bars.height() * std::min(1.0, before_series_[std::size_t(k)] / scale_top()));
            g.fillRect(QRectF(x, bars.bottom() - h, w, h), QColor(kGold.red(), kGold.green(), kGold.blue(), 90));
        }
        const double v = series_[std::size_t(k)];
        const bool now = !done_ && cur_ && k == measured() - 1;
        const QColor c = now ? kScan : v >= kHigh ? kRed : v >= kMedium ? kGold : compare_ ? kOk : kLow;
        const double h = v < 0 ? 2.0 : std::max(2.0, bars.height() * std::min(1.0, v / scale_top()));
        const double inset = compare_ ? w * 0.2 : 0.0;
        g.fillRect(QRectF(x + inset, bars.bottom() - h, w - 2 * inset, h), v < 0 ? kEmpty : c);
    }
    g.setPen(QPen(QColor(142, 142, 147, 150), 1, Qt::DashLine));
    const double ly = bars.bottom() - bars.height() * (kOffer / scale_top());
    g.drawLine(QPointF(bars.left(), ly), QPointF(bars.right(), ly));
    // keyframes
    QFont kf = f;
    kf.setPixelSize(9);
    g.setFont(kf);
    for (int key : keyframes_) {
        const double x = x_of_frame(key);
        g.setPen(QColor(kScan.red(), kScan.green(), kScan.blue(), 90));
        g.drawLine(QPointF(x, bars.top() + 8), QPointF(x, bars.bottom()));
        g.setPen(kScan);
        g.drawText(QRectF(x - 5, bars.top() - 3, 10, 10), Qt::AlignCenter, QStringLiteral("◆"));
    }
    // the tone strip: darkest at the bottom, the frame being read filling from the bottom up
    const QRectF strip(in.left(), bars.bottom() + 6, in.width(), 6 * 6 + 5);
    const int t = tone();
    auto ramp = [](double v) {
        if (v < 0) return kCard;
        const double x = std::min(1.0, v / 0.30) * 4;
        const std::array<QColor, 5> st = {QColor(28, 42, 58), QColor(94, 92, 230), QColor(191, 90, 242), QColor(255, 159, 10), QColor(255, 69, 58)};
        const int a = std::min(3, int(x));
        return mix(st[std::size_t(a)], st[std::size_t(a + 1)], x - a, 255);
    };
    for (int k = 0; k < total; ++k) {
        for (int r = 0; r < kLiveTones; ++r) {
            const QRectF cell(strip.left() + k * slot + 1, strip.bottom() - (r + 1) * 6 - r, std::max(1.0, slot - 2), 6);
            const bool on = k < measured() && (done_ || k < measured() - 1 || r <= t);
            g.fillRect(cell, on ? ramp(band_series_[std::size_t(k)][std::size_t(r)]) : kEmpty);
        }
    }
    // the read and the frame shown
    if (!done_ && cur_) g.fillRect(QRectF(x_of_frame(cur_->frame) - 1, bars.top() - 4, 2, strip.bottom() - bars.top() + 4), kScan);
    if (const LiveSample* s = shown(); s && (done_ || focus_manual_)) g.fillRect(QRectF(x_of_frame(s->frame) - 1, bars.top() - 4, 2, strip.bottom() - bars.top() + 4), kInk);
    // the events' flags
    QFont ef = f;
    ef.setPixelSize(11);
    ef.setWeight(QFont::Bold);
    g.setFont(ef);
    const double fy = strip.bottom() + 6;
    for (std::size_t k = 0; k < events_.size(); ++k) {
        const auto& e = events_[k];
        const QString n = QString::number(k + 1);
        const double w = std::max(20.0, QFontMetricsF(ef).horizontalAdvance(n) + 12);
        double x = x_of_frame(e.peak_frame) - w / 2;
        x = std::clamp(x, in.left(), in.right() - w);
        const QRectF r(x, fy, w, 20);
        g.setPen(int(k) == focus_event_ ? QPen(kInk, 1.5) : Qt::NoPen);
        g.setBrush(e.high ? kRed : kGold);
        g.drawRoundedRect(r, 10, 10);
        g.setPen(kBg);
        g.drawText(r, Qt::AlignCenter, n);
    }
}

void LiveScanView::paintEvent(QPaintEvent*) {
    QPainter g(this);
    g.setRenderHint(QPainter::Antialiasing, true);
    g.fillRect(rect(), kBg);
    paint_picture(g);
    paint_lane(g);
}

void LiveScanView::mousePressEvent(QMouseEvent* e) {
    const QPointF p = e->position();
    // an event's flag
    const QRectF lane = lane_rect();
    if (lane.contains(p) && p.y() > lane.bottom() - 40) {
        const QRectF in = lane.adjusted(14, 10, -14, -12);
        double best = 1e9;
        int hit = -1;
        for (std::size_t k = 0; k < events_.size(); ++k) {
            const double x = in.left() + (double(events_[k].peak_frame) / std::max(1, frames_ - 1)) * in.width();
            if (std::abs(x - p.x()) < 14 && std::abs(x - p.x()) < best) best = std::abs(x - p.x()), hit = int(k);
        }
        if (hit >= 0) focus_event(hit);
        return;
    }
    // the magnifier: the one-frame check on the frame shown
    const QRectF pr = picture_rect();
    if (pr.contains(p) && p.x() > pr.right() - 190 && p.y() > pr.bottom() - 230 && inspect_requested && shown()) {
        set_paused(true);
        inspect_requested();
        return;
    }
    if (pr.contains(p)) set_paused(!paused_);
    QWidget::mousePressEvent(e);
}

void LiveScanView::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
    case Qt::Key_Escape:
        stop();
        if (closed) closed();
        return;
    case Qt::Key_Space:
        if (!done_) set_paused(!paused_);
        return;
    case Qt::Key_Home:
        restart();
        return;
    case Qt::Key_F:
        set_fast(!fast_);
        return;
    case Qt::Key_B:
        set_blocks(!blocks_);
        return;
    case Qt::Key_1: set_view(View::Picture); return;
    case Qt::Key_2: set_view(View::Lifted); return;
    case Qt::Key_3: set_view(View::Heat); return;
    case Qt::Key_4: set_view(View::Difference); return;
    case Qt::Key_I:
        if (inspect_requested && shown()) inspect_requested();
        return;
    default:
        QWidget::keyPressEvent(e);
    }
}

QString LiveScanView::report_text() const {
    QString out;
    QTextStream t(&out);
    auto q = [](QString s) { return QStringLiteral("\"") + s.replace('"', QStringLiteral("\"\"")) + QStringLiteral("\""); };
    t << "RUDRA compression QC report\n";
    t << "Shot," << q(title_) << "\n";
    t << "File," << q(info_) << "\n";
    t << "Frames," << frames_ << "\nRead,every " << step_ << " frame(s)\n";
    t << "Rule," << q(QStringLiteral("8x8 blocks; a shadow block has half its pixels under code 64; lifted +3 stops; blocky when its edge step is over 1.5x its inside step")) << "\n";
    t << "Verdict," << q(verdict_ ? verdict_->text() : QString()) << "\n";
    t << "Blocky shadow blocks across the shot," << QString::number(average() * 100.0, 'f', 2) << "%\n";
    if (compare_) t << "Before the clean," << QString::number(before_average() * 100.0, 'f', 2) << "%\n";
    t << "\nEvent,First timecode,Last timecode,First frame,Last frame,Peak frame,Peak %,Severity,Keyframe\n";
    for (std::size_t k = 0; k < events_.size(); ++k) {
        const auto& e = events_[k];
        t << k + 1 << "," << live_timecode(tc0_ + e.first, fps_) << "," << live_timecode(tc0_ + e.last, fps_) << "," << e.first + 1 << ","
          << e.last + 1 << "," << e.peak_frame + 1 << "," << QString::number(e.peak * 100.0, 'f', 2) << ","
          << (e.high ? "High" : "Medium") << "," << (e.keyframe ? "yes" : "no") << "\n";
    }
    t << "\nFrame,Timecode,Blocky %";
    if (compare_) t << ",Before the clean %";
    for (int r = 0; r < kLiveTones; ++r) t << ",codes " << QString::fromUtf8(kToneName[r]).replace(QStringLiteral("–"), QStringLiteral("-")) << " %";
    t << "\n";
    for (std::size_t k = 0; k < series_.size(); ++k) {
        t << series_frames_[k] + 1 << "," << live_timecode(tc0_ + series_frames_[k], fps_) << ","
          << (series_[k] >= 0 ? QString::number(series_[k] * 100.0, 'f', 2) : QString());
        if (compare_) t << "," << (before_series_[k] >= 0 ? QString::number(before_series_[k] * 100.0, 'f', 2) : QString());
        for (int r = 0; r < kLiveTones; ++r) {
            const double v = band_series_[k][std::size_t(r)];
            t << "," << (v >= 0 ? QString::number(v * 100.0, 'f', 2) : QString());
        }
        t << "\n";
    }
    return out;
}

bool LiveScanView::export_report(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write(report_text().toUtf8());
    return true;
}

}  // namespace rudra::app
