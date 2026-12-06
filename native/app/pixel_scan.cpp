#include "pixel_scan.hpp"

#include <map>

#include <QCheckBox>
#include <QDateTime>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalBlocker>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

#include "clean_compression.hpp"
#include "theme.hpp"

namespace rudra::app {

namespace {

// The tokens of the studio theme.
const QColor kBg(0x16, 0x16, 0x16), kPanel(0x1c, 0x1c, 0x1c), kCard(0x2a, 0x2a, 0x2a), kRaise(0x3a, 0x3a, 0x3a);
const QColor kInk(0xf5, 0xf5, 0xf5), kInk2(0xd1, 0xd1, 0xd1), kInk3(0xa1, 0xa1, 0xa1), kInk4(0x8e, 0x8e, 0x8e);
const QColor kAccent(0x0a, 0x84, 0xff), kAccentLine(0x40, 0x9c, 0xff), kGold(0xff, 0xb3, 0x40), kOk(0x30, 0xd1, 0x58),
    kBad(0xff, 0x45, 0x3a), kViolet(0xbf, 0x5a, 0xf2);

const std::array<float, 256>& lift_table() {
    static const std::array<float, 256> t = [] {
        std::array<float, 256> a{};
        for (int c = 0; c < 256; ++c)
            a[std::size_t(c)] = float(std::min(255.0, std::pow(std::pow(c / 255.0, 2.4) * std::pow(2.0, kScanLiftEv), 1.0 / 2.4) * 255.0));
        return a;
    }();
    return t;
}

QColor mix(const QColor& a, const QColor& b, double t, int alpha) {
    t = std::clamp(t, 0.0, 1.0);
    return QColor(int(a.red() + (b.red() - a.red()) * t), int(a.green() + (b.green() - a.green()) * t),
                  int(a.blue() + (b.blue() - a.blue()) * t), alpha);
}

QColor kind_colour(std::uint8_t kind, double ratio) {
    if (kind == kBlockBlocky) return mix(kGold, kBad, (ratio - kScanBlockyRatio) / 1.5, 255);
    if (kind == kBlockClean) return kOk;
    return kInk4;
}

QFont ui_font(double px, int weight = QFont::Normal, bool mono = false) {
    QFont f(mono ? QStringLiteral("Geist Mono") : QStringLiteral("Geist"));
    if (mono) f.setStyleHint(QFont::Monospace);
    f.setPixelSize(int(std::lround(px)));
    f.setWeight(QFont::Weight(weight));
    return f;
}

QString thousands(long long v) { return QLocale(QLocale::English).toString(v); }

}  // namespace

double scan_lift_code(int code) { return lift_table()[std::size_t(std::clamp(code, 0, 255))]; }
double scan_code_nits(int code) { return std::pow(std::clamp(code, 0, 255) / 255.0, 2.4) * 100.0; }

std::vector<std::uint8_t> scan_luma(const QImage& image) {
    const QImage rgb = image.format() == QImage::Format_RGB888 ? image : image.convertToFormat(QImage::Format_RGB888);
    std::vector<std::uint8_t> out(std::size_t(rgb.width()) * std::size_t(std::max(0, rgb.height())));
    for (int y = 0; y < rgb.height(); ++y) {
        const uchar* r = rgb.constScanLine(y);
        std::uint8_t* o = out.data() + std::size_t(y) * std::size_t(rgb.width());
        for (int x = 0; x < rgb.width(); ++x)
            o[x] = std::uint8_t(std::clamp(int(std::lround(0.2126 * r[3 * x] + 0.7152 * r[3 * x + 1] + 0.0722 * r[3 * x + 2])), 0, 255));
    }
    return out;
}

BlockDetail scan_block_detail(const std::uint8_t* luma, int width, int height, std::ptrdiff_t stride, int bx, int by) {
    BlockDetail d;
    const auto& L = lift_table();
    const int x0 = bx * kScanBlock, y0 = by * kScanBlock;
    if (!luma || x0 + kScanBlock > width || y0 + kScanBlock > height) return d;
    auto at = [&](int x, int y) { return L[luma[std::ptrdiff_t(y) * stride + x]]; };
    int dark = 0;
    double inside = 0;
    for (int j = 0; j < kScanBlock; ++j) {
        double row = 0;
        for (int i = 0; i < kScanBlock; ++i) {
            if (luma[std::ptrdiff_t(y0 + j) * stride + x0 + i] < kScanShadowCode) ++dark;
            if (i + 1 < kScanBlock) {
                const double s = std::fabs(double(at(x0 + i + 1, y0 + j)) - at(x0 + i, y0 + j));
                row += s, inside += s;
            }
            if (j + 1 < kScanBlock) inside += std::fabs(double(at(x0 + i, y0 + j + 1)) - at(x0 + i, y0 + j));
        }
        d.row_inside[j] = row / (kScanBlock - 1);
    }
    d.inside = inside / double(2 * kScanBlock * (kScanBlock - 1));
    d.shadow = double(dark) / double(kScanBlock * kScanBlock);
    // The step across the block's right edge (its left one at the picture's right side), and its bottom (top) one.
    const int ex = x0 + kScanBlock < width ? x0 + kScanBlock : x0 > 0 ? x0 : -1;
    const int ey = y0 + kScanBlock < height ? y0 + kScanBlock : y0 > 0 ? y0 : -1;
    double edge = 0;
    int edges = 0;
    // Only where both sides are shadow: a step from the dark into a flame is the picture, not the codec.
    auto dark_at = [&](int x, int y) { return luma[std::ptrdiff_t(y) * stride + x] < kScanShadowCode; };
    for (int k = 0; k < kScanBlock; ++k) {
        if (ex > 0 && dark_at(ex, y0 + k) && dark_at(ex - 1, y0 + k))
            d.row_edge[k] = std::fabs(double(at(ex, y0 + k)) - at(ex - 1, y0 + k)), edge += d.row_edge[k], ++edges;
        if (ey > 0 && dark_at(x0 + k, ey) && dark_at(x0 + k, ey - 1))
            d.col_edge[k] = std::fabs(double(at(x0 + k, ey)) - at(x0 + k, ey - 1)), edge += d.col_edge[k], ++edges;
    }
    d.edge = edges ? edge / edges : 0.0;
    d.ratio = d.edge / (d.inside + 0.5);
    return d;
}

BlockScan scan_blocks(const std::uint8_t* luma, int width, int height, std::ptrdiff_t stride) {
    BlockScan s;
    s.width = width, s.height = height;
    s.cols = std::max(0, width / kScanBlock), s.rows = std::max(0, height / kScanBlock);
    const std::size_t n = std::size_t(s.cols) * std::size_t(s.rows);
    s.kind.assign(n, kBlockSkip), s.ratio.assign(n, 0.f), s.shadow.assign(n, 0.f);
    if (!luma || n == 0) return s;
    for (int by = 0; by < s.rows; ++by)
        for (int bx = 0; bx < s.cols; ++bx) {
            const int i = s.index(bx, by);
            // The share in shadow first: most blocks of a picture stop here.
            int dark = 0;
            for (int j = 0; j < kScanBlock; ++j) {
                const std::uint8_t* r = luma + std::ptrdiff_t(by * kScanBlock + j) * stride + bx * kScanBlock;
                for (int k = 0; k < kScanBlock; ++k) dark += r[k] < kScanShadowCode;
            }
            s.shadow[std::size_t(i)] = float(dark) / float(kScanBlock * kScanBlock);
            if (dark * 2 <= kScanBlock * kScanBlock) {
                ++s.skip;
                continue;
            }
            const BlockDetail d = scan_block_detail(luma, width, height, stride, bx, by);
            s.ratio[std::size_t(i)] = float(d.ratio);
            const bool blocky = d.ratio > kScanBlockyRatio;
            s.kind[std::size_t(i)] = blocky ? kBlockBlocky : kBlockClean;
            ++(blocky ? s.blocky : s.clean);
        }
    return s;
}

QImage scan_lifted(const QImage& image, double ev) {
    const QImage rgb = image.format() == QImage::Format_RGB888 ? image : image.convertToFormat(QImage::Format_RGB888);
    std::array<uchar, 256> t{};
    for (int c = 0; c < 256; ++c)
        t[std::size_t(c)] = uchar(std::clamp(int(std::lround(std::pow(std::pow(c / 255.0, 2.4) * std::pow(2.0, ev), 1.0 / 2.4) * 255.0)), 0, 255));
    QImage out(rgb.size(), QImage::Format_RGB888);
    for (int y = 0; y < rgb.height(); ++y) {
        const uchar* r = rgb.constScanLine(y);
        uchar* o = out.scanLine(y);
        for (int x = 0; x < 3 * rgb.width(); ++x) o[x] = t[r[x]];
    }
    return out;
}

QImage scan_block_map(const BlockScan& s) {
    QImage m(std::max(1, s.cols), std::max(1, s.rows), QImage::Format_ARGB32);
    m.fill(Qt::transparent);
    for (int by = 0; by < s.rows; ++by)
        for (int bx = 0; bx < s.cols; ++bx) {
            const auto i = std::size_t(s.index(bx, by));
            if (s.kind[i] == kBlockClean) m.setPixelColor(bx, by, QColor(kOk.red(), kOk.green(), kOk.blue(), 64));
            else if (s.kind[i] == kBlockBlocky) {
                QColor c = kind_colour(kBlockBlocky, s.ratio[i]);
                c.setAlpha(170);
                m.setPixelColor(bx, by, c);
            }
        }
    return m;
}

QImage scan_heat(const BlockScan& s) {
    QImage m(std::max(1, s.cols), std::max(1, s.rows), QImage::Format_ARGB32);
    m.fill(Qt::transparent);
    for (int by = 0; by < s.rows; ++by)
        for (int bx = 0; bx < s.cols; ++bx) {
            const auto i = std::size_t(s.index(bx, by));
            if (s.kind[i] == kBlockSkip) continue;
            const double t = std::clamp(double(s.ratio[i]) / 3.0, 0.0, 1.0);
            m.setPixelColor(bx, by, t < 0.5 ? mix(kAccent, kViolet, t * 2, 150) : mix(kViolet, kBad, t * 2 - 1, 170));
        }
    return m;
}

// ---------------------------------------------------------------------------------------------------------------------

namespace {
constexpr int kPanelWidth = 320;
constexpr int kFoot = 40;
constexpr int kMargin = 24;
const char* kViewStyle = R"(
#pixelScanPanel { background: {panel}; border-left: 1px solid {line}; }
QScrollArea#pixelScanPanel > QWidget > QWidget { background: {panel}; }
#pixelScan QPushButton { background: {card}; color: {ink}; border: 1px solid {raise}; border-radius: 10px;
    padding: 0px 14px; font-family: "Geist"; font-size: 14px; min-height: 40px; }
#pixelScan QPushButton:hover { background: {raise}; }
#pixelScan QPushButton#scanSkip { background: transparent; color: {ink-2}; }
#pixelScan QPushButton#scanGo { background: {accent}; border: 0; color: {white}; font-weight: 600; }
#pixelScan QPushButton#scanGo:hover { background: {accent-line}; }
#pixelScan QPushButton#scanCardClose { background: transparent; border: 0; color: {ink-3}; font-size: 13px; min-height: 32px; }
#pixelScan QPushButton#scanClose { background: transparent; border: 0; color: {ink-3}; font-size: 13px; min-height: 28px; padding: 0px 6px; }
#pixelScan QPushButton#scanClose:hover { color: {ink}; }
#pixelScanTitle { color: {ink}; font-family: "Geist"; font-size: 20px; font-weight: 600; }
#pixelScanIntro, #pixelScanLegend, #pixelScanWhat { color: {ink-4}; font-family: "Geist"; font-size: 13px; }
#pixelScanBig { color: {ink}; font-family: "Geist"; font-size: 48px; font-weight: 600; }
#pixelScanBigSub { color: {ink}; font-family: "Geist"; font-size: 15px; font-weight: 500; }
#pixelScanSay { color: {ink}; font-family: "Geist"; font-size: 14px; font-weight: 500; }
#pixelScanSayCard, #pixelScanCard { background: {side}; border-radius: 12px; }
#pixelScanCardText { color: {ink-4}; font-family: "Geist"; font-size: 12px; }
#pixelScanCardTitle { color: {ink}; font-family: "Geist"; font-size: 14px; font-weight: 500; }
#pixelScanStrength, #pixelScanCompare { background: {bg}; border-radius: 8px; }
#pixelScanStrength QPushButton, #pixelScanCompare QPushButton { background: transparent; border: 0; border-radius: 6px;
    color: {ink-2}; font-size: 12px; min-height: 28px; padding: 0px 6px; }
#pixelScanStrength QPushButton:checked, #pixelScanCompare QPushButton:checked { background: {raise}; color: {ink}; }
#pixelScanStrengthNote { color: {ink-4}; font-family: "Geist"; font-size: 12px; }
#pixelScan QCheckBox#scanMotionClean { color: {ink-2}; font-family: "Geist"; font-size: 12px; }
)";

// 1.5 final: the page's colours are the theme's: "{name}" in a style or a label's HTML is that token's colour.
QString themed(QString s) {
    static const QRegularExpression token(QStringLiteral("\\{([a-z0-9-]+)\\}"));
    QRegularExpressionMatch m;
    while ((m = token.match(s)).hasMatch()) s.replace(m.capturedStart(), m.capturedLength(), theme_colour(m.captured(1)).name());
    return s;
}

// The clean / blocky / not-read-yet bar.
class ShareBar : public QWidget {
public:
    explicit ShareBar(QWidget* parent) : QWidget(parent) { setFixedHeight(10); }
    void set(double clean, double blocky) {
        clean_ = clean, blocky_ = blocky;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing, true);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()), 5, 5);
        g.setClipPath(clip);
        g.fillRect(rect(), kRaise);
        const double w = width();
        g.fillRect(QRectF(0, 0, w * clean_, height()), kOk);
        g.fillRect(QRectF(w * clean_, 0, w * blocky_, height()), kGold);
    }

private:
    double clean_ = 0, blocky_ = 0;
};
}  // namespace

PixelScanView::PixelScanView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("pixelScan"));
    setStyleSheet(themed(QString::fromLatin1(kViewStyle)));
    setFocusPolicy(Qt::StrongFocus);
    timer_ = new QTimer(this);
    timer_->setInterval(16);
    connect(timer_, &QTimer::timeout, this, [this] { tick(); });

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("pixelScanPanel"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget(scroll);
    scroll->setWidget(content);
    panel_ = scroll;
    auto* v = new QVBoxLayout(content);
    v->setContentsMargins(20, 24, 20, 24);
    v->setSpacing(14);
    auto* top = new QHBoxLayout;
    auto* title = new QLabel(QStringLiteral("Compression"), content);
    title->setObjectName(QStringLiteral("pixelScanTitle"));
    top->addWidget(title);
    top->addStretch(1);
    auto* close = new QPushButton(QStringLiteral("Close"), content);
    close->setObjectName(QStringLiteral("scanClose"));
    close->setToolTip(QStringLiteral("Back to the viewer (Esc)"));
    close->setFocusPolicy(Qt::NoFocus);
    connect(close, &QPushButton::clicked, this, [this] {
        stop();
        if (closed) closed();
    });
    top->addWidget(close);
    v->addLayout(top);
    // 1.5 final (design audit): after a clean, the same frame before and after it.
    compare_bar_ = new QWidget(content);
    compare_bar_->setObjectName(QStringLiteral("pixelScanCompare"));
    compare_bar_->setAttribute(Qt::WA_StyledBackground);
    {
        auto* ch = new QHBoxLayout(compare_bar_);
        ch->setContentsMargins(2, 2, 2, 2);
        ch->setSpacing(2);
        side_before_ = new QPushButton(QStringLiteral("Before"), compare_bar_);
        side_before_->setObjectName(QStringLiteral("scanSideBefore"));
        side_after_btn_ = new QPushButton(QStringLiteral("After clean"), compare_bar_);
        side_after_btn_->setObjectName(QStringLiteral("scanSideAfter"));
        for (auto* b : {side_before_, side_after_btn_}) {
            b->setCheckable(true);
            b->setFocusPolicy(Qt::NoFocus);
            ch->addWidget(b, 1);
        }
        connect(side_before_, &QPushButton::clicked, this, [this] { show_side(false); });
        connect(side_after_btn_, &QPushButton::clicked, this, [this] { show_side(true); });
    }
    v->addWidget(compare_bar_);
    compare_bar_->hide();
    auto* intro = new QLabel(QStringLiteral("RUDRA reads the shadows block by block, lifted 3 stops: what a brighter grade would show."), content);
    intro->setObjectName(QStringLiteral("pixelScanIntro"));
    intro->setWordWrap(true);
    v->addWidget(intro);
    v->addSpacing(6);
    big_ = new QLabel(content);
    big_->setObjectName(QStringLiteral("pixelScanBig"));
    big_->setTextFormat(Qt::RichText);
    v->addWidget(big_);
    big_sub_ = new QLabel(content);
    big_sub_->setObjectName(QStringLiteral("pixelScanBigSub"));
    big_sub_->setWordWrap(true);
    v->addWidget(big_sub_);
    bar_ = new ShareBar(content);
    v->addWidget(bar_);
    legend_ = new QLabel(content);
    legend_->setObjectName(QStringLiteral("pixelScanLegend"));
    legend_->setTextFormat(Qt::RichText);
    v->addWidget(legend_);
    auto* say_card = new QWidget(content);
    say_card->setObjectName(QStringLiteral("pixelScanSayCard"));
    say_card->setAttribute(Qt::WA_StyledBackground);
    auto* sv = new QVBoxLayout(say_card);
    sv->setContentsMargins(16, 14, 16, 14);
    sv->setSpacing(6);
    say_ = new QLabel(say_card);
    say_->setObjectName(QStringLiteral("pixelScanSay"));
    say_->setWordWrap(true);
    what_ = new QLabel(say_card);
    what_->setObjectName(QStringLiteral("pixelScanWhat"));
    what_->setWordWrap(true);
    sv->addWidget(say_);
    sv->addWidget(what_);
    v->addWidget(say_card);
    v->addStretch(1);

    reading_ = new QWidget(content);
    auto* rh = new QHBoxLayout(reading_);
    rh->setContentsMargins(0, 0, 0, 0);
    rh->setSpacing(10);
    play_ = new QPushButton(QStringLiteral("Pause"), reading_);
    play_->setObjectName(QStringLiteral("scanPlay"));
    play_->setToolTip(QStringLiteral("Pause or play the scan (Space)"));
    play_->setFocusPolicy(Qt::NoFocus);
    connect(play_, &QPushButton::clicked, this, [this] { set_paused(!paused_); });
    skip_ = new QPushButton(QStringLiteral("Skip to result"), reading_);
    skip_->setObjectName(QStringLiteral("scanSkip"));
    skip_->setToolTip(QStringLiteral("Read the rest at once (End)"));
    skip_->setFocusPolicy(Qt::NoFocus);
    connect(skip_, &QPushButton::clicked, this, [this] { finish_now(); });
    rh->addWidget(play_, 1);
    rh->addWidget(skip_, 1);
    v->addWidget(reading_);

    card_ = new QWidget(content);
    card_->setObjectName(QStringLiteral("pixelScanCard"));
    card_->setAttribute(Qt::WA_StyledBackground);
    auto* cv = new QVBoxLayout(card_);
    cv->setContentsMargins(16, 14, 16, 12);
    cv->setSpacing(8);
    card_text_ = new QLabel(card_);
    card_text_->setObjectName(QStringLiteral("pixelScanCardText"));
    card_text_->setWordWrap(true);
    cv->addWidget(card_text_);
    // 1.5 final (design audit): how strongly to clean, here where the clean is asked for (the Source card's
    // Shadows picker is the same setting, clean/shadows).
    strength_ = new QWidget(card_);
    strength_->setObjectName(QStringLiteral("pixelScanStrength"));
    strength_->setAttribute(Qt::WA_StyledBackground);
    {
        auto* sh = new QHBoxLayout(strength_);
        sh->setContentsMargins(2, 2, 2, 2);
        sh->setSpacing(2);
        for (const auto& [id, words] : std::vector<std::pair<QString, QString>>{{QStringLiteral("auto"), QStringLiteral("Auto")},
                                                                               {QStringLiteral("light"), QStringLiteral("Light")},
                                                                               {QStringLiteral("standard"), QStringLiteral("Standard")},
                                                                               {QStringLiteral("strong"), QStringLiteral("Strong")}}) {
            auto* b = new QPushButton(words, strength_);
            b->setObjectName(QStringLiteral("scanStrength_") + id);
            b->setProperty("level", id);
            b->setCheckable(true);
            b->setFocusPolicy(Qt::NoFocus);
            connect(b, &QPushButton::clicked, this, [this, id] {
                QSettings().setValue(QStringLiteral("clean/shadows"), id);
                sync_strength();
                if (strength_changed) strength_changed(id);
            });
            sh->addWidget(b, 1);
        }
    }
    cv->addWidget(strength_);
    strength_note_ = new QLabel(card_);
    strength_note_->setObjectName(QStringLiteral("pixelScanStrengthNote"));
    strength_note_->setWordWrap(true);
    cv->addWidget(strength_note_);
    // 5 Dec 2026: the motion clean (clean_compression.hpp): a movie averaged in time first, every tone.
    motion_ = new QCheckBox(QStringLiteral("Clean in time too (movies)"), card_);
    motion_->setObjectName(QStringLiteral("scanMotionClean"));
    motion_->setFocusPolicy(Qt::NoFocus);
    motion_->setToolTip(QStringLiteral(
        "Each frame of a compressed movie is averaged with two frames before and two after, moved onto it, where they "
        "match: the codec's noise, crawl and colour smear go in every tone, and the picture's detail stays. Closer to the "
        "master on every web encode measured; about four times slower. With it, Auto cleans the shadows one level lighter"));
    motion_->setChecked(QSettings().value(QStringLiteral("clean/motion"), QStringLiteral("auto")).toString() != QLatin1String("off"));
    connect(motion_, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("clean/motion"), on ? QStringLiteral("auto") : QStringLiteral("off"));
        sync_strength();
    });
    cv->addWidget(motion_);
    card_go_ = new QPushButton(card_);
    card_go_->setObjectName(QStringLiteral("scanGo"));
    card_go_->setFocusPolicy(Qt::NoFocus);
    connect(card_go_, &QPushButton::clicked, this, [this] {
        if (cleaning_ && !compare_) {   // 5 Dec 2026: Stop cleaning
            if (stop_requested) stop_requested();
            return;
        }
        if (compare_) {   // after a clean: Done
            stop();
            if (closed) closed();
            return;
        }
        auto go = clean_requested;   // stop() may let the window drop this view's callbacks: keep the call
        stop();
        if (closed) closed();
        if (go) go();
    });
    cv->addWidget(card_go_);
    auto* not_now = new QPushButton(QStringLiteral("Not now"), card_);
    not_now->setObjectName(QStringLiteral("scanCardClose"));
    not_now->setFocusPolicy(Qt::NoFocus);
    connect(not_now, &QPushButton::clicked, this, [this] {
        stop();
        if (closed) closed();
    });
    cv->addWidget(not_now);
    v->addWidget(card_);
    card_->hide();

    insp_ = new PixelInspector(this);
    hide();
}

bool PixelScanView::inspector_shown() const { return QSettings().value(QStringLiteral("pixelScan/inspector"), true).toBool(); }

void PixelScanView::set_inspector_shown(bool on) {
    QSettings().setValue(QStringLiteral("pixelScan/inspector"), on);
    insp_->setVisible(on && active_ && cursor_ >= 0);
    place_children();
    update();
}

void PixelScanView::load(const QImage& frame) {
    frame_ = frame.convertToFormat(QImage::Format_RGB888);
    luma_ = scan_luma(frame_);
    scan_ = scan_blocks(luma_.data(), frame_.width(), frame_.height(), frame_.width());
    frame_grid_ = shadow_block_grid(luma_.data(), frame_.width(), frame_.height(), frame_.width());
    lifted_ = scan_lifted(frame_);
    map_ = scan_block_map(scan_);
    heat_ = scan_heat(scan_);
    // Row by row, each the other way from the last: the cursor never jumps back across the picture.
    order_.clear(), rank_.assign(scan_.kind.size(), 0);
    order_.reserve(scan_.kind.size());
    for (int by = 0; by < scan_.rows; ++by)
        for (int k = 0; k < scan_.cols; ++k) {
            const int bx = by % 2 == 0 ? k : scan_.cols - 1 - k;
            rank_[std::size_t(scan_.index(bx, by))] = int(order_.size());
            order_.push_back(scan_.index(bx, by));
        }
    worst_ = -1;
    float worst = 0.f;
    for (std::size_t i = 0; i < scan_.kind.size(); ++i)
        if (scan_.kind[i] == kBlockBlocky && scan_.ratio[i] > worst) worst = scan_.ratio[i], worst_ = int(i);
    progress_ = 0, counted_ = 0, seen_[0] = seen_[1] = seen_[2] = 0, sel_ = -1, cursor_ = -1, hop_ = 0, speed_ = 1;
}

void PixelScanView::start(const QImage& frame, const QString& title, double seconds) {
    title_ = title;
    cleaning_ = false;
    compare_ = false;
    compare_bar_->hide();
    load(frame);
    rate_ = std::max(1.0, double(order_.size()) / std::max(0.5, seconds));
    active_ = true, paused_ = false;
    card_->hide();
    reading_->show();
    show();
    insp_->set_block(-1);
    insp_->hide();
    sync_panel();
    place_children();
    last_ms_ = QDateTime::currentMSecsSinceEpoch();
    if (seconds > 0) timer_->start();
    else finish_now();   // the result at once: no scan line
    setFocus();
    update();
}

void PixelScanView::show_compare(const QImage& before, const QImage& after, const QString& title, const QString& level) {
    before_frame_ = before, after_frame_ = after, compare_level_ = level;
    cleaning_ = false;
    load(before);
    before_share_ = scan_.blocky_share();
    load(after);
    after_share_ = scan_.blocky_share();
    title_ = title;
    compare_ = true;
    side_after_ = true;
    compare_bar_->show();
    active_ = true, paused_ = false;
    reading_->hide();
    show();
    insp_->set_block(-1);
    insp_->hide();
    finish_now();
    place_children();
    side_before_->setChecked(false);
    side_after_btn_->setChecked(true);
    setFocus();
    update();
}

void PixelScanView::show_side(bool after) {
    if (!compare_) return;
    side_after_ = after;
    const int keep = cursor_;
    load(after ? after_frame_ : before_frame_);
    finish_now();
    if (keep >= 0) set_cursor(-1), set_cursor(keep);   // the same block, before and after
    side_before_->setChecked(!after);
    side_after_btn_->setChecked(after);
    update();
}

void PixelScanView::set_cleaning(bool on) {
    cleaning_ = on;
    sync_panel();
}

void PixelScanView::sync_strength() {
    const QString on = QSettings().value(QStringLiteral("clean/shadows"), QStringLiteral("auto")).toString();
    for (auto* b : strength_->findChildren<QPushButton*>()) b->setChecked(b->property("level").toString() == on);
    static const std::map<QString, QString> notes = {
        {QStringLiteral("auto"), QStringLiteral("Auto picks the strength from the file's bitrate, codec and lifted shadows.")},
        {QStringLiteral("off"), QStringLiteral("Off: only the codec's block grid is cleaned, not the shadows.")},
        {QStringLiteral("light"), QStringLiteral("Light: takes away the worst edges and keeps every grain.")},
        {QStringLiteral("standard"), QStringLiteral("Standard: smooths the block edges in the shadows only.")},
        {QStringLiteral("strong"), QStringLiteral("Strong: for very starved files; may soften fine texture in the shadows.")}};
    const auto it = notes.find(on);
    strength_note_->setText(it == notes.end() ? QString() : it->second);
    if (motion_) {
        const QSignalBlocker quiet(motion_);
        motion_->setChecked(QSettings().value(QStringLiteral("clean/motion"), QStringLiteral("auto")).toString() != QLatin1String("off"));
    }
}

void PixelScanView::stop() {
    active_ = false;
    timer_->stop();
    hide();
}

void PixelScanView::set_paused(bool on) {
    paused_ = on;
    last_ms_ = QDateTime::currentMSecsSinceEpoch();
    if (!on) sel_ = -1;
    sync_panel();
    update();
}

void PixelScanView::finish_now() {
    if (!active_) return;
    timer_->stop();
    progress_ = double(order_.size());
    count_to(progress_);
    if (worst_ >= 0) set_cursor(worst_);
    sync_panel();
    update();
}

int PixelScanView::front_block() const {
    if (order_.empty()) return -1;
    return order_[std::size_t(std::clamp(int(progress_), 0, int(order_.size()) - 1))];
}

void PixelScanView::count_to(double progress) {
    const int upto = std::clamp(int(progress), 0, int(order_.size()));
    int found = -1;
    for (; counted_ < upto; ++counted_) {
        const int b = order_[std::size_t(counted_)];
        const auto k = scan_.kind[std::size_t(b)];
        ++seen_[k];
        if (k == kBlockBlocky && (found < 0 || scan_.ratio[std::size_t(b)] > scan_.ratio[std::size_t(found)])) found = b;
    }
    // The loupe rides the scan's front, and stays a moment on the blockiest block the scan just passed.
    if (found >= 0 && hop_ <= 0.08) {
        set_cursor(found);
        hop_ = 0.45;
    } else if (hop_ <= 0.0) {
        set_cursor(front_block());
    }
}

void PixelScanView::tick() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const double dt = std::clamp((now - last_ms_) / 1000.0, 0.0, 0.1);
    last_ms_ = now;
    if (!active_ || paused_ || finished()) return;
    hop_ -= dt;
    progress_ = std::min(double(order_.size()), progress_ + rate_ * speed_ * dt);
    count_to(progress_);
    if (finished() && worst_ >= 0) set_cursor(worst_);
    sync_panel();
    update();
}

void PixelScanView::set_cursor(int index) {
    if (index == cursor_) return;
    cursor_ = index;
    insp_->set_block(index);
    insp_->setVisible(index >= 0 && inspector_shown());
    place_children();
}

void PixelScanView::select_block(int index) {
    if (index < 0 || index >= int(scan_.kind.size())) return;
    paused_ = true;
    sel_ = index;
    hop_ = 0;
    set_cursor(index);
    sync_panel();
    update();
}

void PixelScanView::select_worst() {
    if (worst_ >= 0) select_block(worst_);
}

void PixelScanView::sync_panel() {
    const int total = int(order_.size());
    const int done = std::clamp(int(progress_), 0, total);
    const int shadow = seen_[1] + seen_[2];
    static const QString legend =
        themed(QStringLiteral("<span style='color:{ok}'>■</span> Clean&nbsp;&nbsp;&nbsp;<span style='color:{gold}'>■</span> "
                              "Blocky&nbsp;&nbsp;&nbsp;<span style='color:{raise}'>■</span> %1"));
    if (!finished()) {
        const int pct = total ? int(std::floor(100.0 * done / total)) : 0;
        big_->setText(themed(QStringLiteral("%1<span style='font-size:24px'>%</span> <span style='font-size:15px; color:{ink-4}; "
                                     "font-weight:400'>read</span>").arg(pct)));
        big_sub_->hide();
        // The bar: of all blocks, the clean and blocky ones read so far; the rest not read yet (or not shadow).
        static_cast<ShareBar*>(bar_)->set(total ? double(seen_[1]) / total : 0.0, total ? double(seen_[2]) / total : 0.0);
        legend_->setText(legend.arg(QStringLiteral("Not read yet")));
        if (seen_[2] > 0)
            say_->setText(QStringLiteral("So far, about 1 in %1 shadow blocks shows the codec's grid.")
                              .arg(std::max(1, int(std::lround(double(shadow) / seen_[2])))));
        else if (shadow > 0)
            say_->setText(QStringLiteral("So far, no shadow block shows the codec's grid."));
        else
            say_->setText(QStringLiteral("No shadows read yet."));
        what_->setText(paused_ ? QStringLiteral("Paused on the block in the loupe. Click any block to look closer.")
                               : QStringLiteral("The loupe follows the scan and stops on the worst block it finds."));
        play_->setText(paused_ ? QStringLiteral("Play") : QStringLiteral("Pause"));
        reading_->show();
        card_->hide();
        return;
    }
    // The verdict.
    const int all = scan_.clean + scan_.blocky;
    const double share = scan_.blocky_share();
    const int pct = int(std::lround(share * 100));
    static_cast<ShareBar*>(bar_)->set(all ? 1.0 - share : 0.0, all ? share : 0.0);
    legend_->setText(legend.arg(QStringLiteral("No shadows")));
    reading_->hide();
    const QString grid = QStringLiteral("Shadow block grid %1; a clean picture stays under 1.15.").arg(frame_grid_, 0, 'f', 2);
    if (all == 0) {
        big_->setText(themed(QStringLiteral("<span style='color:{ink-4}'>—</span>")));
        big_sub_->setText(QStringLiteral("No shadows on this frame to read"));
        say_->setText(QStringLiteral("No block of this frame is mostly under code 64."));
        what_->setText(QStringLiteral("The check reads five frames of the shot and the whole picture's block grid too."));
        card_text_->setText(QStringLiteral("Measures the shot and cleans it if it needs it. Your file is not touched."));
        card_go_->setText(QStringLiteral("Check the whole shot"));
    } else if (share >= 0.10) {
        big_->setText(themed(QStringLiteral("<span style='color:{gold}'>%1<span style='font-size:24px'>%</span></span>").arg(pct)));
        big_sub_->setText(QStringLiteral("of the shadow blocks are blocky"));
        say_->setText(QStringLiteral("Fine at normal exposure. Raise the shadows in a grade and they turn to squares."));
        what_->setText(QStringLiteral("%1 of %2 shadow blocks. %3").arg(thousands(scan_.blocky), thousands(all), grid));
        card_text_->setText(QStringLiteral("A lossless cleaned copy. Your file is not touched; highlights and mid-tones stay as they are."));
        card_go_->setText(QStringLiteral("Clean the shadows"));
    } else {
        big_->setText(themed(QStringLiteral("<span style='color:{ok}'>%1<span style='font-size:24px'>%</span></span>").arg(pct)));
        big_sub_->setText(QStringLiteral("of the shadow blocks are blocky"));
        say_->setText(QStringLiteral("The shadows look clean on this frame."));
        what_->setText(QStringLiteral("%1 of %2 shadow blocks. %3 The check reads five frames of the shot.")
                           .arg(thousands(scan_.blocky), thousands(all), grid));
        card_text_->setText(QStringLiteral("Measures the shot and cleans it if it needs it. Your file is not touched."));
        card_go_->setText(QStringLiteral("Check the whole shot"));
    }
    strength_->show();
    strength_note_->show();
    sync_strength();
    if (compare_) {   // after a clean: before -> after
        const int b = int(std::lround(before_share_ * 100)), a = int(std::lround(after_share_ * 100));
        big_->setText(themed(QStringLiteral("<span style='color:{ink-4}; font-size:28px'>%1%</span> <span style='font-size:28px'>"
                                     "\u2192</span> <span style='color:%3'>%2<span style='font-size:24px'>%</span></span>")
                          .arg(b).arg(a).arg(a < b ? QStringLiteral("{ok}") : QStringLiteral("{gold}"))));
        big_sub_->setText(side_after_ ? QStringLiteral("of the shadow blocks are blocky, after the clean")
                                      : QStringLiteral("of the shadow blocks are blocky, before the clean"));
        const bool in_time = compare_level_.contains(QStringLiteral("motion"), Qt::CaseInsensitive);
        say_->setText(a < b ? (in_time ? QStringLiteral("Cleaned at %1: every tone in time, the shadows also in space.")
                                       : QStringLiteral("Cleaned at %1. Highlights and mid-tones were not touched."))
                                  .arg(compare_level_)
                            : QStringLiteral("Cleaned at %1; the shadows changed little on this frame.").arg(compare_level_));
        what_->setText(QStringLiteral("Before and After clean show the same frame. The cleaned copy is the shot now; "
                                      "your file is not touched."));
        card_text_->setText(QStringLiteral("To clean again at another strength, pick it, then Check compression."));
        card_go_->setText(QStringLiteral("Done"));
        strength_->show();
    }
    card_go_->setEnabled(true);
    if (cleaning_ && !compare_) {   // 5 Dec 2026: the button stops it
        card_text_->setText(QStringLiteral("RUDRA is cleaning this shot now. The check comes back with Before and After "
                                           "on this frame when it is done."));
        card_go_->setText(QStringLiteral("Stop cleaning"));
    }
    big_sub_->show();
    card_->show();
}

QRectF PixelScanView::picture_rect() const {
    const QRectF area(kMargin, kMargin, width() - kPanelWidth - 2 * kMargin, height() - kFoot - kMargin - 8);
    if (frame_.isNull() || area.width() <= 0 || area.height() <= 0) return area;
    const double s = std::min(area.width() / frame_.width(), area.height() / frame_.height());
    const QSizeF size(frame_.width() * s, frame_.height() * s);
    return QRectF(area.center() - QPointF(size.width() / 2, size.height() / 2), size);
}

QRectF PixelScanView::block_rect(int index) const {
    if (index < 0 || scan_.cols <= 0) return {};
    const QRectF p = picture_rect();
    const double s = p.width() / std::max(1, frame_.width());
    const int bx = index % scan_.cols, by = index / scan_.cols;
    return QRectF(p.left() + bx * kScanBlock * s, p.top() + by * kScanBlock * s, kScanBlock * s, kScanBlock * s);
}

void PixelScanView::place_children() {
    panel_->setGeometry(width() - kPanelWidth, 0, kPanelWidth, height());
    {   // The loupe's size follows the picture: about two fifths of its height, 6 to 14 screen pixels a pixel.
        const QRectF pr = picture_rect();
        insp_->set_zoom(std::clamp(int(pr.height() * 0.42 / PixelInspector::kCells), 6, 14));
    }
    if (cursor_ < 0) return;
    // The loupe sits beside its block: up and to the right, else wherever it fits inside the picture.
    const QRectF p = picture_rect();
    const QRectF b = block_rect(cursor_);
    const QSize ls = insp_->size();
    const double gap = 34;
    const QPointF tries[] = {{b.right() + gap, b.top() - gap - ls.height()}, {b.left() - gap - ls.width(), b.top() - gap - ls.height()},
                             {b.right() + gap, b.bottom() + gap}, {b.left() - gap - ls.width(), b.bottom() + gap}};
    QPointF at = tries[0];
    for (const QPointF& t : tries)
        if (p.contains(QRectF(t, QSizeF(ls)))) {
            at = t;
            break;
        }
    at.setX(std::clamp(at.x(), p.left() + 8, std::max(p.left() + 8, p.right() - ls.width() - 8)));
    at.setY(std::clamp(at.y(), p.top() + 8, std::max(p.top() + 8, p.bottom() - ls.height() - 8)));
    insp_->move(at.toPoint());
}

void PixelScanView::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    place_children();
}

void PixelScanView::mousePressEvent(QMouseEvent* e) {
    const QRectF p = picture_rect();
    if (!p.contains(e->position()) || scan_.cols <= 0) return QWidget::mousePressEvent(e);
    const double s = p.width() / std::max(1, frame_.width());
    const int bx = std::clamp(int((e->position().x() - p.left()) / s) / kScanBlock, 0, scan_.cols - 1);
    const int by = std::clamp(int((e->position().y() - p.top()) / s) / kScanBlock, 0, scan_.rows - 1);
    select_block(scan_.index(bx, by));
    setFocus();
}

void PixelScanView::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
        case Qt::Key_Space: set_paused(!paused_); return;
        case Qt::Key_Escape: stop(); if (closed) closed(); return;
        case Qt::Key_End: finish_now(); return;
        case Qt::Key_W: select_worst(); return;
        case Qt::Key_I: set_inspector_shown(!inspector_shown()); return;
        case Qt::Key_M: overlay_ = (overlay_ + 1) % 3; update(); return;
        case Qt::Key_Plus:
        case Qt::Key_Equal: speed_ = std::min(4, speed_ * 2); return;
        case Qt::Key_Minus: speed_ = std::max(1, speed_ / 2); return;
        case Qt::Key_Left:
        case Qt::Key_Right: {
            if (order_.empty()) return;
            const int base = sel_ >= 0 ? sel_ : cursor_ >= 0 ? cursor_ : order_.front();
            const int r = std::clamp(rank_[std::size_t(base)] + (e->key() == Qt::Key_Left ? -1 : 1), 0, int(order_.size()) - 1);
            select_block(order_[std::size_t(r)]);
            return;
        }
        default: QWidget::keyPressEvent(e);
    }
}

void PixelScanView::paintEvent(QPaintEvent*) {
    QPainter g(this);
    g.fillRect(rect(), kBg);
    if (frame_.isNull()) return;
    const QRectF p = picture_rect();
    g.setRenderHint(QPainter::SmoothPixmapTransform, true);
    g.setRenderHint(QPainter::Antialiasing, true);
    {   // The picture, dimmed where the scan has not been yet.
        QPainterPath round;
        round.addRoundedRect(p, 6, 6);
        g.save();
        g.setClipPath(round);
        g.drawImage(p, frame_);
        g.fillRect(p, QColor(0, 0, 0, 115));
        g.restore();
    }
    const double s = p.width() / frame_.width();
    const double bs = kScanBlock * s;
    const int done = std::clamp(int(progress_), 0, int(order_.size()));
    const int full_rows = scan_.cols > 0 ? done / scan_.cols : 0;
    const int part = scan_.cols > 0 ? done % scan_.cols : 0;
    QPainterPath read;
    read.addRect(QRectF(p.left(), p.top(), p.width(), full_rows * bs));
    if (part > 0 && full_rows < scan_.rows) {
        const double x = full_rows % 2 == 0 ? p.left() : p.left() + (scan_.cols - part) * bs;
        read.addRect(QRectF(x, p.top() + full_rows * bs, part * bs, bs));
    }
    if (finished()) read = QPainterPath(), read.addRect(p);
    {   // What the scan has read: lifted +3 EV, the block map over it.
        QPainterPath round;
        round.addRoundedRect(p, 6, 6);
        g.save();
        g.setClipPath(round.intersected(read));
        g.drawImage(p, lifted_);
        if (overlay_ < 2) {
            g.setRenderHint(QPainter::SmoothPixmapTransform, false);
            g.setOpacity(0.85);
            g.drawImage(QRectF(p.left(), p.top(), scan_.cols * bs, scan_.rows * bs), overlay_ == 0 ? map_ : heat_);
            g.setOpacity(1.0);
            g.setRenderHint(QPainter::SmoothPixmapTransform, true);
        }
        g.restore();
    }
    // The scan line: a soft band above it and a glowing line.
    if (!finished()) {
        const double y = p.top() + std::min(full_rows + (part > 0 ? 1 : 0), scan_.rows) * bs;
        QLinearGradient band(0, y - 46, 0, y);
        band.setColorAt(0, QColor(64, 156, 255, 0));
        band.setColorAt(1, QColor(64, 156, 255, 56));
        g.fillRect(QRectF(p.left(), std::max(p.top(), y - 46), p.width(), std::min(46.0, y - p.top())), band);
        for (int k = 3; k >= 1; --k) {
            g.setPen(QPen(QColor(64, 156, 255, 40 * (4 - k)), 2 + k * 3));
            g.drawLine(QPointF(p.left(), y), QPointF(p.right(), y));
        }
        g.setPen(QPen(kAccentLine, 2));
        g.drawLine(QPointF(p.left(), y), QPointF(p.right(), y));
    }
    // The block in the loupe: an amber ring, and a line to the loupe.
    if (cursor_ >= 0) {
        const auto k = scan_.kind[std::size_t(cursor_)];
        const QColor col = kind_colour(k, scan_.ratio[std::size_t(cursor_)]);
        const QRectF b = block_rect(cursor_);
        const double r = std::max(5.0, bs * 0.6);
        const QRectF ring = b.adjusted(-r, -r, r, r);
        g.setBrush(Qt::NoBrush);
        g.setPen(QPen(QColor(col.red(), col.green(), col.blue(), 46), 8));
        g.drawRoundedRect(ring, 4, 4);
        g.setPen(QPen(col, 2));
        g.drawRoundedRect(ring, 4, 4);
        if (insp_->isVisible()) {
            const QRectF l = QRectF(insp_->loupe_rect()).translated(insp_->pos());
            const QPointF from = ring.center();
            QPointF to(std::clamp(from.x(), l.left(), l.right()), std::clamp(from.y(), l.top(), l.bottom()));
            if (l.contains(from)) to = from;
            // Leave the ring at its edge, toward the loupe.
            const QPointF d = to - from;
            const double len = std::hypot(d.x(), d.y());
            if (len > ring.width() / 2 + 2) {
                const QPointF start = from + d * ((ring.width() / 2 + 2) / len);
                g.setPen(QPen(col, 2));
                g.drawLine(start, to);
            }
        }
    }
    // Under the picture.
    g.setPen(kInk4);
    g.setFont(ui_font(13));
    const QString foot = finished() ? QStringLiteral("Click any block to look closer · the scan never changes the picture or the render")
                                    : QStringLiteral("%1 · the scan never changes the picture or the render").arg(title_);
    g.drawText(QRectF(0, p.bottom() + 8, width() - kPanelWidth, kFoot), Qt::AlignCenter, foot);
}

// ---------------------------------------------------------------------------------------------------------------------

PixelInspector::PixelInspector(PixelScanView* view) : QWidget(view), view_(view) {
    setObjectName(QStringLiteral("pixelInspector"));
    setAttribute(Qt::WA_TranslucentBackground);
    set_zoom(14);
}

void PixelInspector::set_zoom(int zoom) {
    zoom_ = std::clamp(zoom, 4, 20);
    const int side = kCells * zoom_ + 6;
    setFixedSize(std::max(side, kPillWidth), side + kCaption);
    update();
}

QRect PixelInspector::loupe_rect() const { return QRect(0, 0, kCells * zoom_ + 6, kCells * zoom_ + 6); }

void PixelInspector::set_block(int index) {
    block_ = index;
    const auto& s = view_->scan_;
    if (index >= 0 && s.cols > 0)
        detail_ = scan_block_detail(view_->luma_.data(), s.width, s.height, s.width, index % s.cols, index / s.cols);
    else
        detail_ = BlockDetail{};
    update();
}

QString PixelInspector::verdict_text() const {
    if (block_ < 0) return QStringLiteral("Waiting for the scan");
    const auto k = view_->scan_.kind[std::size_t(block_)];
    if (k == kBlockBlocky) return QStringLiteral("Blocky: edge steps %1× the inside").arg(detail_.ratio, 0, 'f', 1);
    if (k == kBlockClean) return QStringLiteral("Clean: no step at the block's edge");
    return QStringLiteral("Not shadow: %1 % under code 64").arg(int(std::lround(detail_.shadow * 100)));
}

void PixelInspector::mousePressEvent(QMouseEvent* e) { e->accept(); }   // a click here is not a click on the picture

void PixelInspector::paintEvent(QPaintEvent*) {
    QPainter g(this);
    g.setRenderHint(QPainter::Antialiasing, true);
    const auto& s = view_->scan_;
    const QImage& lifted = view_->lifted_;
    const int kZoom = zoom_;
    const int side = kCells * kZoom;
    const QRectF box(3, 3, side, side);
    // A white ring and a shadow, then the pixels, clipped to the rounded box.
    g.setPen(Qt::NoPen);
    g.setBrush(QColor(0, 0, 0, 120));
    g.drawRoundedRect(box.adjusted(-2, 2, 2, 6), 15, 15);
    g.setBrush(QColor(255, 255, 255, 230));
    g.drawRoundedRect(box.adjusted(-3, -3, 3, 3), 16, 16);
    QPainterPath clip;
    clip.addRoundedRect(box, 14, 14);
    g.save();
    g.setClipPath(clip);
    g.fillRect(box, kBg);
    if (block_ >= 0 && !lifted.isNull() && s.cols > 0) {
        const int x0 = (block_ % s.cols) * kScanBlock - 4, y0 = (block_ / s.cols) * kScanBlock - 4;
        for (int j = 0; j < kCells; ++j)
            for (int i = 0; i < kCells; ++i) {
                const int x = x0 + i, y = y0 + j;
                if (x < 0 || y < 0 || x >= lifted.width() || y >= lifted.height()) continue;
                const uchar* px = lifted.constScanLine(y) + 3 * x;
                g.fillRect(QRectF(box.left() + i * kZoom, box.top() + j * kZoom, kZoom, kZoom), QColor(px[0], px[1], px[2]));
            }
        g.setPen(QPen(QColor(0, 0, 0, 80), 1));
        for (int i = 1; i < kCells; ++i) {
            g.drawLine(QPointF(box.left() + i * kZoom + 0.5, box.top()), QPointF(box.left() + i * kZoom + 0.5, box.bottom()));
            g.drawLine(QPointF(box.left(), box.top() + i * kZoom + 0.5), QPointF(box.right(), box.top() + i * kZoom + 0.5));
        }
        // The codec's 8 x 8 grid: the block's edges, in amber.
        g.setPen(QPen(kGold, 2));
        for (int e : {4, 12}) {
            g.drawLine(QPointF(box.left() + e * kZoom, box.top()), QPointF(box.left() + e * kZoom, box.bottom()));
            g.drawLine(QPointF(box.left(), box.top() + e * kZoom), QPointF(box.right(), box.top() + e * kZoom));
        }
    }
    g.restore();
    // The verdict, a pill under the loupe.
    if (block_ >= 0) {
        const auto k = s.kind[std::size_t(block_)];
        const QColor col = kind_colour(k, detail_.ratio);
        QString text, num;
        if (k == kBlockBlocky) text = QStringLiteral("Edge steps "), num = QStringLiteral("%1×").arg(detail_.ratio, 0, 'f', 1);
        else if (k == kBlockClean) text = QStringLiteral("No step at the edge · "), num = QStringLiteral("clean");
        else text = QStringLiteral("Not shadow · "), num = QStringLiteral("left alone");
        const QString tail = k == kBlockBlocky ? QStringLiteral(" the inside · blocky") : QString();
        QFont f = ui_font(12);
        QFont fb = ui_font(12, QFont::DemiBold);
        const double w = QFontMetricsF(f).horizontalAdvance(text + tail) + QFontMetricsF(fb).horizontalAdvance(num) + 20;
        const QRectF pill(box.left() - 3, box.bottom() + 8, std::min(w, double(width())), 24);
        g.setPen(Qt::NoPen);
        g.setBrush(QColor(22, 22, 22, 228));
        g.drawRoundedRect(pill, 8, 8);
        double x = pill.left() + 10;
        g.setFont(f);
        g.setPen(kInk);
        g.drawText(QRectF(x, pill.top(), pill.width(), pill.height()), Qt::AlignVCenter | Qt::AlignLeft, text);
        x += QFontMetricsF(f).horizontalAdvance(text);
        g.setFont(fb);
        g.setPen(col);
        g.drawText(QRectF(x, pill.top(), pill.width(), pill.height()), Qt::AlignVCenter | Qt::AlignLeft, num);
        x += QFontMetricsF(fb).horizontalAdvance(num);
        g.setFont(f);
        g.setPen(kInk);
        g.drawText(QRectF(x, pill.top(), pill.width(), pill.height()), Qt::AlignVCenter | Qt::AlignLeft, tail);
    }
}

}  // namespace rudra::app
