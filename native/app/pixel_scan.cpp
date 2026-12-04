#include "pixel_scan.hpp"

#include <QDateTime>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

#include "clean_compression.hpp"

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
constexpr int kBarHeight = 44;
constexpr int kInspectorWidth = 268;
constexpr int kMargin = 12;
const char* kViewStyle = R"(
#pixelScanBar { background: #1c1c1c; border-top: 1px solid #2a2a2a; }
#pixelScan QPushButton { background: #2a2a2a; color: #d1d1d1; border: 1px solid #3a3a3a; border-radius: 6px;
    padding: 3px 10px; font-family: "Geist"; font-size: 12px; min-height: 20px; }
#pixelScan QPushButton:hover { background: #3a3a3a; color: #f5f5f5; }
#pixelScan QPushButton:checked { background: #1d3a5c; border-color: #409cff; color: #f5f5f5; }
#pixelScan QPushButton#scanGo { background: #0a84ff; border-color: #409cff; color: #ffffff; font-weight: 600; }
#pixelScan QPushButton#scanGo:hover { background: #409cff; }
#pixelScan QPushButton#scanPill { background: rgba(28,28,28,235); border-color: #484848; border-radius: 13px; padding: 4px 12px; }
#pixelScan QPushButton#inspCorner, #pixelScan QPushButton#inspHide { background: transparent; border: 1px solid transparent;
    padding: 0px; min-height: 18px; min-width: 22px; max-width: 22px; color: #a1a1a1; font-size: 12px; }
#pixelScan QPushButton#inspCorner:hover, #pixelScan QPushButton#inspHide:hover { background: #3a3a3a; color: #f5f5f5; }
#pixelScanCount { color: #a1a1a1; font-family: "Geist"; font-size: 12px; }
#pixelScanCard { background: rgba(28,28,28,242); border: 1px solid #3a3a3a; border-radius: 10px; }
#pixelScanCardTitle { color: #f5f5f5; font-family: "Geist"; font-size: 14px; font-weight: 600; }
#pixelScanCardText { color: #a1a1a1; font-family: "Geist"; font-size: 12px; }
)";
}  // namespace

PixelScanView::PixelScanView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("pixelScan"));
    setStyleSheet(QString::fromLatin1(kViewStyle));
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(false);
    timer_ = new QTimer(this);
    timer_->setInterval(16);
    connect(timer_, &QTimer::timeout, this, [this] { tick(); });

    bar_ = new QWidget(this);
    bar_->setObjectName(QStringLiteral("pixelScanBar"));
    bar_->setAttribute(Qt::WA_StyledBackground);
    auto* h = new QHBoxLayout(bar_);
    h->setContentsMargins(12, 8, 12, 8);
    h->setSpacing(6);
    auto button = [&](const QString& text, const QString& tip, auto&& fn) {
        auto* b = new QPushButton(text, bar_);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        connect(b, &QPushButton::clicked, this, fn);
        h->addWidget(b);
        return b;
    };
    play_ = button(QStringLiteral("Pause"), QStringLiteral("Pause or play the scan (Space)"), [this] { set_paused(!paused_); });
    play_->setObjectName(QStringLiteral("scanPlay"));
    button(QStringLiteral("◀"), QStringLiteral("The block before (Left)"), [this] {
        const int r = sel_ >= 0 ? rank_[std::size_t(sel_)] : front_block() >= 0 ? rank_[std::size_t(front_block())] : 0;
        if (!order_.empty()) select_block(order_[std::size_t(std::max(0, r - 1))]);
    })->setObjectName(QStringLiteral("scanPrev"));
    button(QStringLiteral("▶"), QStringLiteral("The next block (Right)"), [this] {
        const int r = sel_ >= 0 ? rank_[std::size_t(sel_)] : front_block() >= 0 ? rank_[std::size_t(front_block())] : -1;
        if (!order_.empty()) select_block(order_[std::size_t(std::min(int(order_.size()) - 1, r + 1))]);
    })->setObjectName(QStringLiteral("scanNext"));
    button(QStringLiteral("Worst block"), QStringLiteral("Jump to the blockiest shadow block (W)"), [this] { select_worst(); })
        ->setObjectName(QStringLiteral("scanWorst"));
    button(QStringLiteral("Restart"), QStringLiteral("Scan the frame again"), [this] {
        progress_ = 0, counted_ = 0, seen_[0] = seen_[1] = seen_[2] = 0, sel_ = -1, cursor_ = -1, hop_ = 0;
        if (card_) card_->hide();
        set_paused(false);
    })->setObjectName(QStringLiteral("scanRestart"));
    h->addSpacing(8);
    map_btn_ = button(QStringLiteral("Block map"), QStringLiteral("What is drawn over the lifted picture: the block map, the heat "
                                                                    "of the edge steps, or the lifted picture only"),
                      [this] {
                          overlay_ = (overlay_ + 1) % 3;
                          sync_bar();
                          update();
                      });
    map_btn_->setObjectName(QStringLiteral("scanOverlay"));
    speed_btn_ = button(QStringLiteral("1×"), QStringLiteral("Scan speed"), [this] {
        speed_ = speed_ >= 4 ? 1 : speed_ * 2;
        sync_bar();
    });
    speed_btn_->setObjectName(QStringLiteral("scanSpeed"));
    h->addSpacing(8);
    count_ = new QLabel(bar_);
    count_->setObjectName(QStringLiteral("pixelScanCount"));
    count_->setTextFormat(Qt::RichText);
    h->addWidget(count_, 1);
    button(QStringLiteral("Close"), QStringLiteral("Back to the viewer (Esc)"), [this] {
        stop();
        if (closed) closed();
    })->setObjectName(QStringLiteral("scanClose"));

    // The card when the scan is done.
    card_ = new QWidget(this);
    card_->setObjectName(QStringLiteral("pixelScanCard"));
    card_->setAttribute(Qt::WA_StyledBackground);
    card_->setFixedWidth(380);
    auto* cv = new QVBoxLayout(card_);
    cv->setContentsMargins(16, 14, 16, 14);
    cv->setSpacing(6);
    card_title_ = new QLabel(card_);
    card_title_->setObjectName(QStringLiteral("pixelScanCardTitle"));
    card_title_->setWordWrap(true);
    card_text_ = new QLabel(card_);
    card_text_->setObjectName(QStringLiteral("pixelScanCardText"));
    card_text_->setWordWrap(true);
    cv->addWidget(card_title_);
    cv->addWidget(card_text_);
    auto* ch = new QHBoxLayout;
    ch->setSpacing(6);
    ch->setContentsMargins(0, 6, 0, 0);
    card_go_ = new QPushButton(card_);
    card_go_->setObjectName(QStringLiteral("scanGo"));
    connect(card_go_, &QPushButton::clicked, this, [this] {
        auto go = clean_requested;   // stop() may let the window drop this view's callbacks: keep the call
        stop();
        if (closed) closed();
        if (go) go();
    });
    auto* card_close = new QPushButton(QStringLiteral("Close"), card_);
    card_close->setObjectName(QStringLiteral("scanCardClose"));
    connect(card_close, &QPushButton::clicked, this, [this] {
        stop();
        if (closed) closed();
    });
    ch->addWidget(card_go_);
    ch->addWidget(card_close);
    ch->addStretch(1);
    cv->addLayout(ch);
    card_->hide();

    insp_ = new PixelInspector(this);
    pill_ = new QPushButton(QStringLiteral("▦  Pixel inspector"), this);
    pill_->setObjectName(QStringLiteral("scanPill"));
    pill_->setToolTip(QStringLiteral("Show the pixel inspector"));
    pill_->setFocusPolicy(Qt::NoFocus);
    connect(pill_, &QPushButton::clicked, this, [this] { set_inspector_shown(true); });
    pill_->hide();
    hide();
}

bool PixelScanView::inspector_shown() const { return QSettings().value(QStringLiteral("pixelScan/inspector"), true).toBool(); }

void PixelScanView::set_inspector_shown(bool on) {
    QSettings().setValue(QStringLiteral("pixelScan/inspector"), on);
    insp_->setVisible(on && active_);
    pill_->setVisible(!on && active_);
    place_children();
}

void PixelScanView::start(const QImage& frame, const QString& title, double seconds) {
    frame_ = frame.convertToFormat(QImage::Format_RGB888);
    title_ = title;
    luma_ = scan_luma(frame_);
    scan_ = scan_blocks(luma_.data(), frame_.width(), frame_.height(), frame_.width());
    frame_grid_ = shadow_block_grid(luma_.data(), frame_.width(), frame_.height(), frame_.width());
    lifted_ = scan_lifted(frame_);
    map_ = scan_block_map(scan_);
    heat_ = scan_heat(scan_);
    // Row by row, each the other way from the last: the scan's cursor never jumps back across the picture.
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
    rate_ = std::max(1.0, double(order_.size()) / std::max(0.5, seconds));
    progress_ = 0, counted_ = 0, seen_[0] = seen_[1] = seen_[2] = 0, sel_ = -1, cursor_ = -1, hop_ = 0, speed_ = 1;
    active_ = true, paused_ = false;
    card_->hide();
    show();
    insp_->setVisible(inspector_shown());
    pill_->setVisible(!inspector_shown());
    insp_->set_block(-1);
    sync_bar();
    place_children();
    last_ms_ = QDateTime::currentMSecsSinceEpoch();
    timer_->start();
    setFocus();
    update();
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
    sync_bar();
    update();
}

void PixelScanView::finish_now() {
    if (!active_) return;
    progress_ = double(order_.size());
    count_to(progress_);
    if (worst_ >= 0) set_cursor(worst_);
    show_card();
    sync_bar();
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
    // The cursor rides the scan's front, and stops a moment on the blockiest block the scan just passed.
    if (found >= 0 && hop_ <= 0.08) {
        set_cursor(found);
        hop_ = 0.32;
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
    if (finished()) {
        if (worst_ >= 0) set_cursor(worst_);
        show_card();
    }
    sync_bar();
    update();
}

void PixelScanView::set_cursor(int index) {
    if (index == cursor_) return;
    cursor_ = index;
    insp_->set_block(index);
    place_children();
}

void PixelScanView::select_block(int index) {
    if (index < 0 || index >= int(scan_.kind.size())) return;
    paused_ = true;
    sel_ = index;
    hop_ = 0;
    set_cursor(index);
    sync_bar();
    update();
}

void PixelScanView::select_worst() {
    if (worst_ >= 0) select_block(worst_);
}

void PixelScanView::show_card() {
    const int shadow = scan_.clean + scan_.blocky;
    const double share = scan_.blocky_share();
    const QString grid = QStringLiteral("Shadow block grid on this frame %1 (a clean picture is 1.00).").arg(frame_grid_, 0, 'f', 2);
    if (shadow == 0) {
        card_title_->setText(QStringLiteral("No shadows on this frame to read"));
        card_text_->setText(QStringLiteral("No block of this frame is mostly under code 64. The check reads five frames of "
                                           "the shot; it measures the whole picture's block grid too."));
        card_go_->setText(QStringLiteral("Check the whole shot"));
    } else if (share >= 0.10) {
        card_title_->setText(QStringLiteral("%1 % of the shadow blocks are blocky").arg(int(std::lround(share * 100))));
        card_text_->setText(QStringLiteral("Lifted +3 stops, %1 of the %2 shadow blocks on this frame step at the codec's "
                                           "8 × 8 grid. %3 Cleaning measures the whole shot and makes a lossless cleaned "
                                           "copy; the original file is untouched.")
                                .arg(thousands(scan_.blocky), thousands(shadow), grid));
        card_go_->setText(QStringLiteral("Clean the shadows"));
    } else {
        card_title_->setText(QStringLiteral("The shadows look clean on this frame"));
        card_text_->setText(QStringLiteral("Lifted +3 stops, %1 of the %2 shadow blocks step at the block grid (%3 %). %4 The "
                                           "check reads five frames of the shot.")
                                .arg(thousands(scan_.blocky), thousands(shadow)).arg(int(std::lround(share * 100))).arg(grid));
        card_go_->setText(QStringLiteral("Check the whole shot"));
    }
    card_->adjustSize();
    card_->show();
    card_->raise();
    place_children();
}

void PixelScanView::sync_bar() {
    play_->setText(finished() ? QStringLiteral("Done") : paused_ ? QStringLiteral("Play") : QStringLiteral("Pause"));
    play_->setEnabled(!finished());
    static const char* overlays[] = {"Block map", "Heat", "Lifted only"};
    map_btn_->setText(QString::fromLatin1(overlays[overlay_]));
    speed_btn_->setText(QStringLiteral("%1×").arg(speed_));
    const int done = std::clamp(int(progress_), 0, int(order_.size()));
    const QString state = finished() ? QStringLiteral("Done") : paused_ ? QStringLiteral("Paused") : QStringLiteral("Scanning");
    if (narrow_) {
        count_->setText(QStringLiteral("%1 / %2 · <span style='color:#30d158'>%3</span> · "
                                       "<span style='color:#ffb340'>%4</span>")
                            .arg(thousands(done), thousands((long long)order_.size()), thousands(seen_[1]), thousands(seen_[2])));
        count_->setToolTip(QStringLiteral("Blocks read / all · clean · blocky; %1 not shadow").arg(thousands(seen_[0])));
        return;
    }
    count_->setToolTip({});
    count_->setText(QStringLiteral("<span style='color:#f5f5f5'>%1</span> · %2 / %3 blocks · "
                                   "<span style='color:#30d158'>clean %4</span> · "
                                   "<span style='color:#ffb340'>blocky %5</span> · not shadow %6")
                        .arg(state, thousands(done), thousands((long long)order_.size()), thousands(seen_[1]),
                             thousands(seen_[2]), thousands(seen_[0])));
}

QRectF PixelScanView::picture_rect() const {
    const QRectF area(kMargin, kMargin, width() - 2 * kMargin, height() - kBarHeight - 2 * kMargin);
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

QPointF PixelScanView::block_centre(int index) const { return block_rect(index).center(); }

void PixelScanView::place_children() {
    bar_->setGeometry(0, height() - kBarHeight, width(), kBarHeight);
    {   // A narrow viewer: Restart and the speed go, the counts shorten.
        const bool narrow = width() < 980;
        if (auto* r = bar_->findChild<QPushButton*>(QStringLiteral("scanRestart"))) r->setVisible(!narrow);
        speed_btn_->setVisible(!narrow);
        if (auto* w = bar_->findChild<QPushButton*>(QStringLiteral("scanWorst")))
            w->setText(narrow ? QStringLiteral("Worst") : QStringLiteral("Worst block"));
        if (narrow != narrow_) narrow_ = narrow, sync_bar();
    }
    const QRectF p = picture_rect();
    const int top = int(p.top()) + 10;
    insp_->fit(int(p.height()) - 20);
    const int ih = insp_->height();
    const int left = int(p.left()) + 10, right = int(p.right()) - 10 - kInspectorWidth;
    const int bottom = std::max(top, int(p.bottom()) - 10 - ih);
    int corner = corner_;
    if (corner < 0) {   // on its own: top right, unless the cursor is under it
        const QRect tr(right, top, kInspectorWidth, ih);
        corner = tr.adjusted(-16, -16, 16, 16).intersects(block_rect(cursor_).toAlignedRect()) ? 0 : 1;
    }
    const QPoint at(corner == 0 || corner == 2 ? left : right, corner < 2 ? top : bottom);
    insp_->setGeometry(QRect(at, QSize(kInspectorWidth, ih)));
    pill_->adjustSize();
    pill_->move(int(p.right()) - 10 - pill_->width(), top);
    if (card_->isVisible()) {
        card_->adjustSize();
        card_->move(int(p.left()) + 14, int(p.bottom()) - 14 - card_->height());
    }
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
    g.drawImage(p, frame_);
    const double s = p.width() / frame_.width();
    const double bs = kScanBlock * s;
    // What the scan has read: whole rows, and the part of the row it is on.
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
    g.save();
    g.setClipPath(read);
    g.drawImage(p, lifted_);
    if (overlay_ < 2) {
        g.setRenderHint(QPainter::SmoothPixmapTransform, false);
        const QRectF blocks(p.left(), p.top(), scan_.cols * bs, scan_.rows * bs);
        g.drawImage(blocks, overlay_ == 0 ? map_ : heat_);
        g.setRenderHint(QPainter::SmoothPixmapTransform, true);
    }
    g.restore();
    g.setRenderHint(QPainter::Antialiasing, true);
    // The row the scan is on.
    if (!finished() && full_rows < scan_.rows) {
        const QRectF band(p.left(), p.top() + full_rows * bs, p.width(), bs);
        g.fillRect(band, QColor(kAccent.red(), kAccent.green(), kAccent.blue(), 28));
        g.setPen(QPen(QColor(kAccentLine.red(), kAccentLine.green(), kAccentLine.blue(), 150), 1));
        g.drawLine(band.topLeft(), band.topRight());
        g.drawLine(band.bottomLeft(), band.bottomRight());
    }
    // The cursor: a crosshair through the block, its outline, and a tag.
    if (cursor_ >= 0) {
        const QRectF b = block_rect(cursor_);
        const QPointF c = b.center();
        const auto k = scan_.kind[std::size_t(cursor_)];
        const QColor col = kind_colour(k, scan_.ratio[std::size_t(cursor_)]);
        g.setPen(QPen(QColor(255, 255, 255, 46), 1));
        g.drawLine(QPointF(p.left(), c.y()), QPointF(b.left() - 6, c.y()));
        g.drawLine(QPointF(b.right() + 6, c.y()), QPointF(p.right(), c.y()));
        g.drawLine(QPointF(c.x(), p.top()), QPointF(c.x(), b.top() - 6));
        g.drawLine(QPointF(c.x(), b.bottom() + 6), QPointF(c.x(), p.bottom()));
        const QRectF ring = b.adjusted(-std::max(3.0, bs), -std::max(3.0, bs), std::max(3.0, bs), std::max(3.0, bs));
        g.setPen(QPen(col, 2));
        g.setBrush(Qt::NoBrush);
        g.drawRect(ring);
        const int bx = cursor_ % scan_.cols, by = cursor_ / scan_.cols;
        const QString verdict = k == kBlockBlocky ? QStringLiteral("blocky %1×").arg(scan_.ratio[std::size_t(cursor_)], 0, 'f', 2)
                                : k == kBlockClean ? QStringLiteral("clean %1×").arg(scan_.ratio[std::size_t(cursor_)], 0, 'f', 2)
                                                   : QStringLiteral("not shadow");
        const QString tag = QStringLiteral("x %1  y %2  ·  %3").arg(bx * kScanBlock).arg(by * kScanBlock).arg(verdict);
        g.setFont(ui_font(11, QFont::Medium, true));
        const QFontMetricsF fm(g.font());
        QRectF t(0, 0, fm.horizontalAdvance(tag) + 16, fm.height() + 8);
        t.moveTopLeft(QPointF(ring.right() + 8, ring.top() - t.height() - 4));
        if (t.right() > p.right()) t.moveRight(ring.left() - 8);
        if (t.top() < p.top()) t.moveTop(ring.bottom() + 4);
        g.setPen(Qt::NoPen);
        g.setBrush(QColor(22, 22, 22, 225));
        g.drawRoundedRect(t, 5, 5);
        g.setBrush(col);
        g.drawEllipse(QPointF(t.left() + 8, t.center().y()), 3, 3);
        g.setPen(kInk);
        g.drawText(t.adjusted(14, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, tag);
    }
    // The title chip.
    g.setFont(ui_font(12, QFont::Medium));
    const QString chip = QStringLiteral("Pixel check · %1 · shadows lifted +3 EV").arg(title_);
    const QFontMetricsF fm(g.font());
    const QRectF c(p.left() + 10, p.top() + 10, fm.horizontalAdvance(chip) + 20, 26);
    if (!(insp_->isVisible() && insp_->geometry().intersects(c.toAlignedRect()))) {
        g.setPen(Qt::NoPen);
        g.setBrush(QColor(22, 22, 22, 215));
        g.drawRoundedRect(c, 13, 13);
        g.setPen(kInk2);
        g.drawText(c, Qt::AlignCenter, chip);
    }
    // The progress line along the picture's foot.
    if (!order_.empty()) {
        const double f = double(done) / double(order_.size());
        g.fillRect(QRectF(p.left(), p.bottom() - 2, p.width(), 2), QColor(255, 255, 255, 30));
        g.fillRect(QRectF(p.left(), p.bottom() - 2, p.width() * f, 2), finished() ? kOk : kAccentLine);
    }
}

// ---------------------------------------------------------------------------------------------------------------------

namespace {
constexpr int kCells = 16, kPad = 14, kTitle = 34, kPlot = 58, kReadRow = 17;
int inspector_height(int cell, bool plot) { return kTitle + kCells * cell + (plot ? 10 + kPlot : 0) + 8 + 4 * kReadRow + 8 + 22 + 10; }
}  // namespace

PixelInspector::PixelInspector(PixelScanView* view) : QWidget(view), view_(view) {
    setObjectName(QStringLiteral("pixelInspector"));
    setFixedSize(kInspectorWidth, inspector_height(cell_, plot_));
    setAttribute(Qt::WA_StyledBackground, false);
    corner_ = new QPushButton(QStringLiteral("⇱"), this);
    corner_->setObjectName(QStringLiteral("inspCorner"));
    corner_->setFocusPolicy(Qt::NoFocus);
    hide_ = new QPushButton(QStringLiteral("–"), this);
    hide_->setObjectName(QStringLiteral("inspHide"));
    hide_->setFocusPolicy(Qt::NoFocus);
    hide_->setToolTip(QStringLiteral("Hide the pixel inspector (I)"));
    corner_->move(kInspectorWidth - 56, 8);
    hide_->move(kInspectorWidth - 30, 8);
    auto tip = [this] {
        static const char* names[] = {"top left", "top right", "bottom right", "bottom left"};
        corner_->setToolTip(view_->corner_ < 0 ? QStringLiteral("Out of the cursor's way on its own; click to pin it to a corner")
                                               : QStringLiteral("Pinned %1; click for the next corner").arg(QString::fromLatin1(names[view_->corner_ == 2 ? 3 : view_->corner_ == 3 ? 2 : view_->corner_])));
    };
    tip();
    connect(corner_, &QPushButton::clicked, this, [this, tip] {
        // Auto, then pinned top left, top right, bottom right, bottom left, then auto again.
        static const int next[] = {1, 3, 2, 0};   // 0 TL -> 1 TR -> 3 BR -> 2 BL -> auto
        auto& c = view_->corner_;
        c = c < 0 ? 0 : c == 2 ? -1 : next[c];
        tip();
        view_->place_children();
    });
    connect(hide_, &QPushButton::clicked, this, [this] { view_->set_inspector_shown(false); });
}

void PixelInspector::fit(int h) {
    int cell = 15;
    bool plot = true;
    while (cell > 8 && inspector_height(cell, plot) > h) {
        if (plot && cell <= 12) plot = false, cell = 15;   // the profile goes before the cells get small
        else --cell;
    }
    if (cell != cell_ || plot != plot_) {
        cell_ = cell, plot_ = plot;
        setFixedSize(kInspectorWidth, inspector_height(cell_, plot_));
        update();
    }
}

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
    if (k == kBlockBlocky) return QStringLiteral("Blocky: the edge steps %1× the inside").arg(detail_.ratio, 0, 'f', 2);
    if (k == kBlockClean) return QStringLiteral("Clean: no step at the block's edge");
    return QStringLiteral("Not shadow: left alone (%1 % under code 64)").arg(int(std::lround(detail_.shadow * 100)));
}

void PixelInspector::mousePressEvent(QMouseEvent* e) { e->accept(); }   // a click here is not a click on the picture

void PixelInspector::paintEvent(QPaintEvent*) {
    QPainter g(this);
    g.setRenderHint(QPainter::Antialiasing, true);
    const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    g.setPen(QPen(kRaise, 1));
    g.setBrush(QColor(kPanel.red(), kPanel.green(), kPanel.blue(), 245));
    g.drawRoundedRect(box, 10, 10);
    const auto& s = view_->scan_;
    const auto kind = block_ >= 0 ? s.kind[std::size_t(block_)] : kBlockSkip;
    const QColor vcol = block_ < 0 ? kInk4 : kind_colour(kind, detail_.ratio);
    // Title bar.
    g.setPen(Qt::NoPen);
    g.setBrush(vcol);
    g.drawEllipse(QPointF(kPad + 3, 18), 4, 4);
    g.setPen(kInk);
    g.setFont(ui_font(12, QFont::DemiBold));
    g.drawText(QRectF(kPad + 14, 8, 140, 20), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("Pixel inspector"));
    if (block_ >= 0) {
        g.setPen(kInk4);
        g.setFont(ui_font(10, QFont::Normal, true));
        g.drawText(QRectF(kPad + 112, 8, 90, 20), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("%1, %2").arg((block_ % s.cols) * kScanBlock).arg((block_ / s.cols) * kScanBlock));
    }
    g.setPen(QPen(kCard, 1));
    g.drawLine(QPointF(1, kTitle - 4), QPointF(width() - 1, kTitle - 4));

    const int kCell = cell_;
    const QRectF grid(kPad - 1 + (kCells * (15 - kCell)) / 2.0, kTitle, kCells * kCell, kCells * kCell);
    const auto* luma = view_->luma_.data();
    if (block_ < 0 || !luma) {
        g.fillRect(grid, kBg);
        g.setPen(kInk4);
        g.setFont(ui_font(12));
        g.drawText(grid, Qt::AlignCenter, QStringLiteral("The scan's cursor\nshows here"));
        return;
    }
    const int bx = block_ % s.cols, by = block_ / s.cols;
    const int ox = bx * kScanBlock - 4, oy = by * kScanBlock - 4;
    auto code = [&](int x, int y) -> int {
        if (x < 0 || y < 0 || x >= s.width || y >= s.height) return -1;
        return luma[std::ptrdiff_t(y) * s.width + x];
    };
    // The 16 x 16 pixels, shaded as lifted +3 EV, their codes written in.
    g.setFont(ui_font(7, QFont::Medium, true));
    for (int j = 0; j < kCells; ++j)
        for (int i = 0; i < kCells; ++i) {
            const QRectF c(grid.left() + i * kCell, grid.top() + j * kCell, kCell, kCell);
            const int v = code(ox + i, oy + j);
            if (v < 0) {
                g.fillRect(c, kBg);
                continue;
            }
            const int l = int(std::lround(scan_lift_code(v)));
            g.fillRect(c, QColor(l, l, l));
            if (kCell < 13) continue;   // too small to read: the shades say it
            g.setPen(l > 140 ? QColor(0, 0, 0, 200) : QColor(255, 255, 255, 150));
            g.drawText(c, Qt::AlignCenter, QString::number(v));
        }
    // The block, and the row whose step across the edge is the largest.
    const QRectF blk(grid.left() + 4 * kCell, grid.top() + 4 * kCell, 8 * kCell, 8 * kCell);
    int worst_row = 0;
    for (int r = 1; r < kScanBlock; ++r)
        if (detail_.row_edge[r] > detail_.row_edge[worst_row]) worst_row = r;
    g.setBrush(Qt::NoBrush);
    g.setPen(QPen(kGold, 1.2));
    g.drawRect(QRectF(grid.left(), grid.top() + (4 + worst_row) * kCell, grid.width(), kCell).adjusted(0.5, 0.5, -0.5, -0.5));
    g.setPen(QPen(kAccentLine, 1.5));
    g.drawRect(blk);
    // A tick on each row at the right edge, and each column at the bottom: red where it steps, green where it does not.
    const double limit = kScanBlockyRatio * (detail_.inside + 0.5);
    g.setPen(Qt::NoPen);
    for (int k = 0; k < kScanBlock; ++k) {
        g.setBrush(detail_.row_edge[k] > limit ? kBad : kOk);
        g.drawRect(QRectF(blk.right() - 1.5, blk.top() + k * kCell + 3, 3, kCell - 6));
        g.setBrush(detail_.col_edge[k] > limit ? kBad : kOk);
        g.drawRect(QRectF(blk.left() + k * kCell + 3, blk.bottom() - 1.5, kCell - 6, 3));
    }
    // The row's profile, lifted.
    const QRectF plot(kPad - 1, grid.bottom() + 10, kCells * 15, plot_ ? kPlot : -2);
    if (plot_) {
    g.fillRect(plot, kBg);
    double vals[kCells];
    double lo = 255, hi = 0;
    for (int i = 0; i < kCells; ++i) {
        const int v = code(ox + i, oy + 4 + worst_row);
        vals[i] = v < 0 ? -1 : scan_lift_code(v);
        if (v >= 0) lo = std::min(lo, vals[i]), hi = std::max(hi, vals[i]);
    }
    if (hi - lo < 8) {
        const double m = (hi + lo) / 2;
        lo = m - 4, hi = m + 4;
    }
    const QRectF pa = plot.adjusted(4, 14, -4, -6);
    auto px = [&](int i) { return pa.left() + (i + 0.5) * pa.width() / kCells; };
    auto py = [&](double v) { return pa.bottom() - (v - lo) / (hi - lo) * pa.height(); };
    g.setPen(kInk4);
    g.setFont(ui_font(9));
    g.drawText(plot.adjusted(6, 2, -6, 0), Qt::AlignTop | Qt::AlignLeft, QStringLiteral("Row %1, lifted +3 EV").arg(worst_row + 1));
    g.drawText(plot.adjusted(6, 2, -6, 0), Qt::AlignTop | Qt::AlignRight,
               QStringLiteral("edge %1 · inside %2").arg(detail_.row_edge[worst_row], 0, 'f', 1).arg(detail_.row_inside[worst_row], 0, 'f', 1));
    const bool steps = detail_.row_edge[worst_row] > limit;
    for (double x : {pa.left() + 4 * pa.width() / kCells, pa.left() + 12 * pa.width() / kCells}) {
        g.setPen(QPen(x > pa.center().x() && steps ? kBad : kRaise, 1, Qt::DashLine));
        g.drawLine(QPointF(x, pa.top()), QPointF(x, pa.bottom()));
    }
    QPainterPath line;
    bool first = true;
    for (int i = 0; i < kCells; ++i) {
        if (vals[i] < 0) continue;
        const QPointF q(px(i), py(vals[i]));
        if (first) line.moveTo(q), first = false;
        else line.lineTo(q);
    }
    g.setPen(QPen(kInk4, 1));
    g.setBrush(Qt::NoBrush);
    g.drawPath(line);
    g.setPen(Qt::NoPen);
    for (int i = 0; i < kCells; ++i)
        if (vals[i] >= 0) {
            g.setBrush(i >= 4 && i < 12 ? kInk : kInk3);
            g.drawEllipse(QPointF(px(i), py(vals[i])), 2.2, 2.2);
        }
    }
    // The readouts.
    const int c0 = int(std::lround(double(code(bx * kScanBlock + 4, by * kScanBlock + 4))));
    const struct {
        QString label, value;
        QColor colour;
    } rows[] = {
        {QStringLiteral("Edge / inside"), QStringLiteral("%1  (limit %2)").arg(detail_.ratio, 0, 'f', 2).arg(kScanBlockyRatio, 0, 'f', 2),
         kind == kBlockSkip ? kInk2 : vcol},
        {QStringLiteral("Edge step · inside"), QStringLiteral("%1 · %2 codes").arg(detail_.edge, 0, 'f', 1).arg(detail_.inside, 0, 'f', 1), kInk},
        {QStringLiteral("Centre pixel"), QStringLiteral("code %1 · %2 nits").arg(c0).arg(scan_code_nits(c0), 0, 'f', c0 < 40 ? 2 : 1), kInk},
        {QStringLiteral("Shadow share"), QStringLiteral("%1 % under code 64").arg(int(std::lround(detail_.shadow * 100))), kInk},
    };
    double y = plot.bottom() + 8;
    for (const auto& r : rows) {
        g.setFont(ui_font(11));
        g.setPen(kInk3);
        g.drawText(QRectF(kPad, y, 110, kReadRow), Qt::AlignVCenter | Qt::AlignLeft, r.label);
        g.setFont(ui_font(11, QFont::Medium, true));
        g.setPen(r.colour);
        g.drawText(QRectF(kPad + 100, y, width() - 2 * kPad - 100, kReadRow), Qt::AlignVCenter | Qt::AlignRight, r.value);
        y += kReadRow;
    }
    // The verdict.
    const QRectF v(kPad - 1, y + 8, width() - 2 * kPad + 2, 22);
    g.setPen(Qt::NoPen);
    g.setBrush(QColor(vcol.red(), vcol.green(), vcol.blue(), 38));
    g.drawRoundedRect(v, 5, 5);
    g.setPen(vcol);
    g.setFont(ui_font(11, QFont::DemiBold));
    g.drawText(v.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, verdict_text());
}

}  // namespace rudra::app
