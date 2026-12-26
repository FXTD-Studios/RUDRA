#include "dead_pixels_view.hpp"

#include "clean_compression.hpp"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QTimer>
#include <QToolTip>
#include <QSettings>
#include <QSignalBlocker>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rudra::app {
namespace {
constexpr int kPanelWidth = 360;
constexpr int kMargin = 24;
constexpr int kFoot = 40;
constexpr int kModesH = 40;    // 10 Dec 2026: Picture | Stands out | Lifted +3, above the picture
constexpr int kStripH = 148;   // the evidence strip under the picture (only with evidence)
constexpr int kMaxBubbles = 8; // magnified bubbles: the first eight spots (the rest: rings)
constexpr int kStepMs = 520;   // the strip's player: one frame read every half second
const QColor kBg(0x16, 0x16, 0x16), kInk(0xf5, 0xf5, 0xf5), kInk3(0xa1, 0xa1, 0xa1), kInk4(0x8e, 0x8e, 0x8e);
const QColor kAccent(0x0a, 0x84, 0xff), kGold(0xff, 0x9f, 0x0a), kOk(0x30, 0xd1, 0x58);

const char* kStyle = R"(
#deadPixelsPanel { background: #1c1c1c; border-left: 1px solid #000; }
QScrollArea#deadPixelsPanel > QWidget > QWidget { background: #1c1c1c; }
#deadPixels QPushButton { background: #272727; color: #d8d8d8; border: 1px solid #383838; border-radius: 2px;
    padding: 0px 14px; font-family: "Geist"; font-size: 14px; min-height: 40px; }
#deadPixels QPushButton:hover { background: #383838; }
#deadPixels QPushButton#deadFix { background: #3a3f47; border: 1px solid #6e9fd6; color: #ffffff; font-weight: 600; min-height: 44px; }
#deadPixels QPushButton#deadFix:hover { background: #9cc0e8; }
#deadPixels QPushButton#deadFix[undo="true"] { background: #454545; font-weight: 500; }
#deadPixels QPushButton#deadClose { background: transparent; border: 0; color: #a0a0a0; font-size: 13px; min-height: 28px; padding: 0px 6px; }
#deadPixels QPushButton#deadClose:hover { color: #d8d8d8; }
#deadPixels #deadSides { background: #111113; border-radius: 2px; }
#deadPixels #deadSides QPushButton { background: transparent; border: 0; border-radius: 2px; color: #c0c0c0; font-size: 12px;
    min-height: 28px; padding: 0px 6px; }
#deadPixels #deadSides QPushButton:checked { background: #454545; color: #d8d8d8; }
#deadPixels #deadList { background: #232325; border-radius: 12px; }
#deadPixels #deadList QPushButton { background: transparent; border: 0; border-bottom: 1px solid #272727; border-radius: 0px;
    text-align: left; padding: 10px 14px; min-height: 0px; font-size: 13px; }
#deadPixels #deadList QPushButton:checked { background: rgba(10, 132, 255, 0.18); }
#deadPixels #deadLoupes { background: #232325; border-radius: 12px; }
#deadTitle { color: #d8d8d8; font-family: "Geist"; font-size: 20px; font-weight: 600; }
#deadHead { color: #d8d8d8; font-family: "Geist"; font-size: 17px; font-weight: 600; }
#deadIntro, #deadFoot, #deadLoupeCaption { color: #909090; font-family: "Geist"; font-size: 12px; }
#deadSelTitle { color: #d8d8d8; font-family: "Geist"; font-size: 12px; font-weight: 600; }
#deadDoubt { color: #e0893c; font-family: "Geist"; font-size: 12px; }
#deadModes { background: #111113; border-radius: 2px; }
#deadModes QPushButton { background: transparent; border: 0; border-radius: 2px; color: #a0a0a0; font-family: "Geist";
    font-size: 12px; min-height: 28px; padding: 0px 12px; }
#deadModes QPushButton:checked { background: #454545; color: #d8d8d8; font-weight: 600; }
#deadModes QPushButton:disabled { color: #555555; }
#deadChartCaption { color: #909090; font-family: "Geist"; font-size: 11px; }
#deadPixels QCheckBox { color: #c0c0c0; font-family: "Geist"; font-size: 13px; }
)";

QColor pixel_colour(const DeadPixel& d) {
    return QColor::fromRgbF(std::clamp(d.r, 0.f, 1.f), std::clamp(d.g, 0.f, 1.f), std::clamp(d.b, 0.f, 1.f));
}

QIcon swatch(const QColor& c) {
    QPixmap p(12, 12);
    p.fill(Qt::transparent);
    QPainter g(&p);
    g.setRenderHint(QPainter::Antialiasing);
    g.setPen(QPen(QColor(255, 255, 255, 60), 1));
    g.setBrush(c);
    g.drawRoundedRect(QRectF(0.5, 0.5, 11, 11), 3, 3);
    return QIcon(p);
}
}  // namespace

// The chosen pixel and its neighbours, 9 x 9, magnified: before or after the fix.
class DeadPixelLoupe : public QWidget {
public:
    DeadPixelLoupe(DeadPixelView* view, bool after) : QWidget(view), view_(view), after_(after) { setFixedSize(120, 120); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter g(this);
        g.fillRect(rect(), kBg);
        const int i = view_->sel_;
        const QImage& img = after_ ? view_->frame_fixed_ : view_->frame_;
        if (i < 0 || i >= int(view_->pixels_.size()) || img.isNull()) return;
        const DeadPixel& d = view_->pixels_[std::size_t(i)];
        const double sx = view_->src_w_ > 0 ? double(img.width()) / view_->src_w_ : 1.0;
        const double sy = view_->src_h_ > 0 ? double(img.height()) / view_->src_h_ : 1.0;
        const int cx = std::clamp(int(std::floor((d.x + 0.5) * sx)), 0, img.width() - 1);
        const int cy = std::clamp(int(std::floor((d.y + 0.5) * sy)), 0, img.height() - 1);
        const double cell = width() / 9.0;
        for (int y = 0; y < 9; ++y)
            for (int x = 0; x < 9; ++x) {
                const int px = cx + x - 4, py = cy + y - 4;
                const QColor c = px < 0 || py < 0 || px >= img.width() || py >= img.height() ? kBg : img.pixelColor(px, py);
                g.fillRect(QRectF(x * cell, y * cell, cell + 0.5, cell + 0.5), c);
            }
        // The spot: every pixel the fix fills (5 Dec 2026: a fault through the debayer or a codec is a few pixels).
        g.setPen(QPen(after_ ? kOk : kGold, 2));
        g.setBrush(Qt::NoBrush);
        const std::uint64_t mask = d.mask ? d.mask : kDeadPixelCentre;
        for (int b = 0; b < kDeadPixelMaskBits; ++b) {
            if (!(mask >> b & 1u)) continue;
            const int mx = b % 7 - 3, my = b / 7 - 3;
            const int lx = int(std::floor((d.x + mx + 0.5) * sx)) - cx + 4, ly = int(std::floor((d.y + my + 0.5) * sy)) - cy + 4;
            if (lx < 0 || ly < 0 || lx > 8 || ly > 8) continue;
            const bool left = lx == 0 || !(mask >> (b - 1) & 1u) || b % 7 == 0, right = lx == 8 || b % 7 == 6 || !(mask >> (b + 1) & 1u);
            const bool top = ly == 0 || b < 7 || !(mask >> (b - 7) & 1u), bottom = ly == 8 || b + 7 >= kDeadPixelMaskBits || !(mask >> (b + 7) & 1u);
            const QRectF r(lx * cell, ly * cell, cell, cell);
            if (left) g.drawLine(r.topLeft(), r.bottomLeft());
            if (right) g.drawLine(r.topRight(), r.bottomRight());
            if (top) g.drawLine(r.topLeft(), r.topRight());
            if (bottom) g.drawLine(r.bottomLeft(), r.bottomRight());
        }
    }

private:
    DeadPixelView* view_;
    bool after_;
};

// 10 Dec 2026: the chosen spot's code in each frame read against the ring around it, a dot on the frame playing now.
class DeadPixelChart : public QWidget {
public:
    explicit DeadPixelChart(DeadPixelView* view, QWidget* parent) : QWidget(parent), view_(view) {
        setObjectName(QStringLiteral("deadChart"));
        setFixedHeight(96);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing);
        g.setPen(Qt::NoPen);
        g.setBrush(QColor(0x11, 0x11, 0x13));
        g.drawRoundedRect(QRectF(rect()), 8, 8);
        const DeadPixelTrace* t = view_->trace(view_->sel_);
        if (!t || t->code.empty()) return;
        const int n = int(t->code.size());
        const QRectF r = QRectF(rect()).adjusted(10, 10, -10, -10);
        auto at = [&](int i, float v) {
            return QPointF(r.left() + (n > 1 ? r.width() * i / (n - 1) : r.width() / 2), r.bottom() - std::clamp(v, 0.f, 1.f) * r.height());
        };
        const bool fixed = view_->after_ && view_->included(view_->sel_);
        QPolygonF ring, code;
        for (int i = 0; i < n; ++i) {
            ring << at(i, t->ring[std::size_t(i)]);
            code << at(i, fixed ? t->ring[std::size_t(i)] : t->code[std::size_t(i)]);
        }
        g.setBrush(Qt::NoBrush);
        g.setPen(QPen(QColor(0x6b, 0x74, 0x82), 2));
        g.drawPolyline(ring);
        const QColor c = !view_->included(view_->sel_) ? kInk4 : fixed ? kOk : kAccent;
        g.setPen(QPen(c, 2.5));
        g.drawPolyline(code);
        const int f = std::clamp(view_->play_, 0, n - 1);
        g.setPen(QPen(QColor(255, 255, 255, 60), 1));
        g.drawLine(QPointF(code[f].x(), r.top()), QPointF(code[f].x(), r.bottom()));
        g.setPen(QPen(QColor(0x11, 0x11, 0x13), 2));
        g.setBrush(c);
        g.drawEllipse(code[f], 4.5, 4.5);
    }

private:
    DeadPixelView* view_;
};

DeadPixelView::DeadPixelView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("deadPixels"));
    setStyleSheet(QString::fromLatin1(kStyle));
    setFocusPolicy(Qt::StrongFocus);

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("deadPixelsPanel"));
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
    auto* title = new QLabel(QStringLiteral("Dead pixels (Experimental)"), content);   // audit Mo7, 11 Dec 2026
    title->setObjectName(QStringLiteral("deadTitle"));
    top->addWidget(title);
    top->addStretch(1);
    auto* close = new QPushButton(QStringLiteral("Close"), content);
    close->setObjectName(QStringLiteral("deadClose"));
    close->setToolTip(QStringLiteral("Back to the viewer (Esc)"));
    close->setFocusPolicy(Qt::NoFocus);
    connect(close, &QPushButton::clicked, this, [this] {
        stop();
        if (closed) closed();
    });
    top->addWidget(close);
    v->addLayout(top);

    sides_ = new QWidget(content);
    sides_->setObjectName(QStringLiteral("deadSides"));
    sides_->setAttribute(Qt::WA_StyledBackground);
    {
        auto* sh = new QHBoxLayout(sides_);
        sh->setContentsMargins(2, 2, 2, 2);
        sh->setSpacing(2);
        side_before_ = new QPushButton(QStringLiteral("Before"), sides_);
        side_before_->setObjectName(QStringLiteral("deadSideBefore"));
        side_after_ = new QPushButton(QStringLiteral("After"), sides_);
        side_after_->setObjectName(QStringLiteral("deadSideAfter"));
        for (auto* b : {side_before_, side_after_}) {
            b->setCheckable(true);
            b->setFocusPolicy(Qt::NoFocus);
            sh->addWidget(b, 1);
        }
        connect(side_before_, &QPushButton::clicked, this, [this] { set_after(false); });
        connect(side_after_, &QPushButton::clicked, this, [this] { set_after(true); });
    }
    v->addWidget(sides_);

    head_ = new QLabel(content);
    head_->setObjectName(QStringLiteral("deadHead"));
    head_->setWordWrap(true);
    v->addWidget(head_);
    intro_ = new QLabel(content);
    intro_->setObjectName(QStringLiteral("deadIntro"));
    intro_->setWordWrap(true);
    v->addWidget(intro_);

    list_ = new QWidget(content);
    list_->setObjectName(QStringLiteral("deadList"));
    list_->setAttribute(Qt::WA_StyledBackground);
    list_layout_ = new QVBoxLayout(list_);
    list_layout_->setContentsMargins(0, 0, 0, 0);
    list_layout_->setSpacing(0);
    v->addWidget(list_);
    go_ = new QPushButton(content);
    go_->setObjectName(QStringLiteral("deadFix"));
    go_->setFocusPolicy(Qt::NoFocus);
    connect(go_, &QPushButton::clicked, this, [this] {
        if (pixels_.empty() || (!fixed_ && chosen().empty())) return;
        fixed_ = !fixed_;
        set_after(fixed_);
        sync_panel();
        if (fix_changed) fix_changed(fixed_);
    });
    v->addWidget(go_);
    foot_ = new QLabel(QStringLiteral("Kept with this shot and carried into every frame and render. Your source file is "
                                      "never changed."), content);
    foot_->setObjectName(QStringLiteral("deadFoot"));
    foot_->setWordWrap(true);
    foot_->setAlignment(Qt::AlignHCenter);
    v->addWidget(foot_);

    loupes_ = new QWidget(content);
    loupes_->setObjectName(QStringLiteral("deadLoupes"));
    loupes_->setAttribute(Qt::WA_StyledBackground);
    {
        auto* lv = new QVBoxLayout(loupes_);
        lv->setContentsMargins(14, 12, 14, 12);
        lv->setSpacing(8);
        sel_title_ = new QLabel(loupes_);
        sel_title_->setObjectName(QStringLiteral("deadSelTitle"));
        lv->addWidget(sel_title_);
        auto* lh = new QHBoxLayout;
        lh->setSpacing(12);
        loupe_before_ = new DeadPixelLoupe(this, false);
        loupe_after_ = new DeadPixelLoupe(this, true);
        loupe_before_->setObjectName(QStringLiteral("deadLoupeBefore"));
        loupe_after_->setObjectName(QStringLiteral("deadLoupeAfter"));
        for (auto [l, words] : {std::pair<QWidget*, const char*>{loupe_before_, "Before"},
                                std::pair<QWidget*, const char*>{loupe_after_, "After · from the pixels around it"}}) {
            auto* col = new QVBoxLayout;
            col->setSpacing(6);
            l->setParent(loupes_);
            col->addWidget(l, 0, Qt::AlignHCenter);
            auto* cap = new QLabel(QString::fromUtf8(words), loupes_);
            cap->setObjectName(QStringLiteral("deadLoupeCaption"));
            cap->setAlignment(Qt::AlignHCenter);
            cap->setWordWrap(true);
            col->addWidget(cap);
            lh->addLayout(col, 1);
        }
        lv->addLayout(lh);
        auto* cap = new QLabel(QStringLiteral("Its code in each frame read, against the ring around it"), loupes_);
        cap->setObjectName(QStringLiteral("deadChartCaption"));
        lv->addWidget(cap);
        chart_ = new DeadPixelChart(this, loupes_);
        lv->addWidget(chart_);
        doubt_ = new QLabel(loupes_);
        doubt_->setObjectName(QStringLiteral("deadDoubt"));
        doubt_->setWordWrap(true);
        lv->addWidget(doubt_);
        include_box_ = new QCheckBox(QStringLiteral("Fix this one"), loupes_);
        include_box_->setObjectName(QStringLiteral("deadInclude"));
        include_box_->setFocusPolicy(Qt::NoFocus);
        connect(include_box_, &QCheckBox::toggled, this, [this](bool on) { set_included(sel_, on); });
        lv->addWidget(include_box_);
    }
    v->addWidget(loupes_);

    watch_ = new QCheckBox(QStringLiteral("Watch for new ones on every import"), content);
    watch_->setObjectName(QStringLiteral("deadWatch"));
    watch_->setToolTip(QStringLiteral("Read a few frames of every shot you open, in the background, and say here and in "
                                      "the Source card's Picture health when a sensor pixel is stuck"));
    watch_->setChecked(QSettings().value(QStringLiteral("deadPixels/watch"), dead_watch_default()).toBool());
    connect(watch_, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("deadPixels/watch"), on); });
    v->addWidget(watch_);
    auto* profiles = new QPushButton(QStringLiteral("Camera pixel profiles..."), content);
    profiles->setObjectName("deadCameraProfiles");
    connect(profiles, &QPushButton::clicked, this, &DeadPixelView::review_camera);
    v->addWidget(profiles);
    // 1.5.2: not offered. On a lens-cap clip every spot is left unticked, so nothing can be recorded, and two ordinary
    // clips confirm too few spots; it was never checked on a real camera. Shots keep the fixes they already have.
    profiles->hide();
    v->addStretch(1);

    // 10 Dec 2026: the views of the picture, over it.
    modes_ = new QWidget(this);
    modes_->setObjectName(QStringLiteral("deadModes"));
    modes_->setAttribute(Qt::WA_StyledBackground);
    {
        auto* mh = new QHBoxLayout(modes_);
        mh->setContentsMargins(3, 3, 3, 3);
        mh->setSpacing(2);
        mode_picture_ = new QPushButton(QStringLiteral("Picture"), modes_);
        mode_stands_ = new QPushButton(QStringLiteral("Stands out"), modes_);
        mode_lifted_ = new QPushButton(QStringLiteral("Lifted +3"), modes_);
        mode_picture_->setObjectName(QStringLiteral("deadModePicture"));
        mode_stands_->setObjectName(QStringLiteral("deadModeStands"));
        mode_lifted_->setObjectName(QStringLiteral("deadModeLifted"));
        mode_stands_->setToolTip(QStringLiteral("Every pixel that stood out from the ring around it, brighter the more frames read "
                                                "it did: the scene's flicker fades, the sensor's faults stay"));
        mode_lifted_->setToolTip(QStringLiteral("The frame lifted 3 stops through BT.1886, as a raised exposure or HDR shadows "
                                                "show it: black pixels show best here"));
        for (auto [b, m] : {std::pair{mode_picture_, Mode::Picture}, std::pair{mode_stands_, Mode::StandsOut},
                            std::pair{mode_lifted_, Mode::Lifted}}) {
            b->setCheckable(true);
            b->setFocusPolicy(Qt::NoFocus);
            mh->addWidget(b);
            connect(b, &QPushButton::clicked, this, [this, m = m] { set_mode(m); });
        }
    }
    modes_->adjustSize();
    anim_ = new QTimer(this);
    anim_->setInterval(33);
    connect(anim_, &QTimer::timeout, this, [this] { tick(); });

    hide();
}

void DeadPixelView::set_evidence(const std::vector<DeadPixel>& found, std::vector<DeadPixelTrace> traces,
                                 std::vector<std::uint8_t> stood, int w, int h) {
    ev_found_ = found;
    ev_traces_ = std::move(traces);
    ev_stood_ = std::move(stood);
    ev_w_ = w, ev_h_ = h;
    if (ev_traces_.size() != ev_found_.size()) ev_traces_.clear();
    if (ev_stood_.size() != std::size_t(std::max(0, w)) * std::size_t(std::max(0, h))) ev_stood_.clear();
}

void DeadPixelView::align_traces() {
    traces_.assign(pixels_.size(), DeadPixelTrace{});
    for (std::size_t k = 0; k < pixels_.size(); ++k)
        for (std::size_t j = 0; j < ev_found_.size() && j < ev_traces_.size(); ++j)
            if (ev_found_[j].x == pixels_[k].x && ev_found_[j].y == pixels_[k].y) {
                traces_[k] = ev_traces_[j];
                break;
            }
}

const DeadPixelTrace* DeadPixelView::trace(int i) const {
    if (i < 0 || i >= int(traces_.size()) || traces_[std::size_t(i)].code.empty()) return nullptr;
    return &traces_[std::size_t(i)];
}

void DeadPixelView::set_mode(Mode m) {
    if (m == Mode::StandsOut && ev_stood_.empty()) m = Mode::Picture;
    mode_ = m;
    if (m == Mode::StandsOut && stands_.isNull()) stands_ = stands_out_image();
    if (m == Mode::Lifted && lifted_.isNull()) lifted_ = lifted(frame_), lifted_fixed_ = lifted(frame_fixed_);
    sync_panel();
    update();
}

QImage DeadPixelView::lifted(const QImage& from) const {
    if (from.isNull()) return from;
    // +3 stops through BT.1886 (2.4): code^2.4 x 8, back, capped at white (tools/compression_eval/metrics.lift)
    uchar lut[256];
    for (int i = 0; i < 256; ++i)
        lut[i] = uchar(std::lround(std::pow(std::min(1.0, std::pow(i / 255.0, 2.4) * 8.0), 1.0 / 2.4) * 255.0));
    QImage out = from.convertToFormat(QImage::Format_RGB888);
    for (int y = 0; y < out.height(); ++y) {
        uchar* row = out.scanLine(y);
        for (int x = 0; x < out.width() * 3; ++x) row[x] = lut[row[x]];
    }
    return out;
}

QImage DeadPixelView::stands_out_image() const {
    if (frame_.isNull() || ev_stood_.empty() || ev_w_ <= 0 || ev_h_ <= 0) return {};
    const int w = frame_.width(), h = frame_.height();
    QImage out(w, h, QImage::Format_RGB888);
    for (int y = 0; y < h; ++y) {   // the scene, faint and cold, for where things are
        const uchar* s = frame_.constScanLine(y);
        uchar* o = out.scanLine(y);
        for (int x = 0; x < w; ++x) {
            const double l = (0.2126 * s[x * 3] + 0.7152 * s[x * 3 + 1] + 0.0722 * s[x * 3 + 2]);
            o[x * 3] = uchar(l * 0.10), o[x * 3 + 1] = uchar(l * 0.17), o[x * 3 + 2] = uchar(l * 0.22);
        }
    }
    const int read = std::max(1, frames_);
    const double sx = double(w) / ev_w_, sy = double(h) / ev_h_;
    QPainter g(&out);
    g.setRenderHint(QPainter::Antialiasing);
    g.setCompositionMode(QPainter::CompositionMode_Plus);
    g.setPen(Qt::NoPen);
    const double glow = std::max(6.0, 18.0 * w / 1920.0);
    for (int y = 0; y < ev_h_; ++y)
        for (int x = 0; x < ev_w_; ++x) {
            const int n = ev_stood_[std::size_t(y) * std::size_t(ev_w_) + std::size_t(x)];
            if (!n) continue;
            const double a = std::pow(std::min(1.0, double(n) / read), 2.2);
            const QPointF c((x + 0.5) * sx, (y + 0.5) * sy);
            if (a < 0.1) {   // the scene's: a faint speck
                g.setBrush(QColor(200, 225, 240, int(255 * std::min(1.0, a * 3.0))));
                g.drawRect(QRectF(c.x() - 0.5, c.y() - 0.5, 1, 1));
                continue;
            }
            QRadialGradient rg(c, glow);
            rg.setColorAt(0.0, QColor(220, 240, 255, int(255 * a)));
            rg.setColorAt(0.15, QColor(170, 215, 240, int(170 * a)));
            rg.setColorAt(1.0, QColor(0, 0, 0, 0));
            g.setBrush(rg);
            g.drawEllipse(c, glow, glow);
        }
    return out;
}

void DeadPixelView::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    if (active_) anim_->start();
}

void DeadPixelView::hideEvent(QHideEvent* e) {
    anim_->stop();
    QWidget::hideEvent(e);
}

void DeadPixelView::tick() {
    if (!isVisible() || !active_) {
        anim_->stop();
        return;
    }
    const qint64 ms = clock_.isValid() ? clock_.elapsed() : 0;
    int n = 0;
    for (const auto& t : traces_) n = std::max(n, int(t.code.size()));
    if (n > 0 && ms - last_step_ >= kStepMs) {
        last_step_ = ms;
        play_ = (play_ + 1) % n;
        if (chart_) chart_->update();
    }
    update();
}

std::vector<DeadPixel> DeadPixelView::chosen() const {
    std::vector<DeadPixel> out;
    for (std::size_t i = 0; i < pixels_.size(); ++i)
        if (i < include_.size() && include_[i]) out.push_back(pixels_[i]);
    return out;
}

void DeadPixelView::review_camera() {
    if (busy_ || !active_ || src_w_ < 7 || src_h_ < 7) return;
    const auto suggestions = review_pixel_profiles(this, QSize(src_w_, src_h_), samples, chosen(), fixed_);
    if (suggestions.empty() || fixed_ || busy_ || !active_) return;
    int first = -1;
    for (auto spot : suggestions) {
        const auto it = std::find_if(pixels_.begin(), pixels_.end(), [&](const auto& p) {
            return p.x == spot.x && p.y == spot.y;
        });
        if (it != pixels_.end()) {
            const auto index = std::size_t(it - pixels_.begin());
            include_[index] = 1;
            if (first < 0) first = int(index);
        } else {
            spot.frames = 0;
            spot.doubt = DeadPixelDoubt::Review;
            if (first < 0) first = int(pixels_.size());
            pixels_.push_back(spot);
            include_.push_back(1);
            traces_.emplace_back();
        }
    }
    rebuild_rows();
    frame_fixed_ = fixed_frame();
    if (!lifted_.isNull()) lifted_fixed_ = lifted(frame_fixed_);
    if (pixels_changed) pixels_changed(pixels_);
    select(first);
    sync_panel();
    set_after(true);
    update();
}

void DeadPixelView::set_included(int i, bool on) {
    if (i < 0 || i >= int(include_.size()) || bool(include_[std::size_t(i)]) == on) return;
    include_[std::size_t(i)] = on;
    frame_fixed_ = fixed_frame();
    if (!lifted_.isNull()) lifted_fixed_ = lifted(frame_fixed_);
    if (fixed_ && chosen().empty()) {   // the last one taken out: the fix is off
        fixed_ = false;
        after_ = false;
        if (fix_changed) fix_changed(false);
    } else if (fixed_ && fix_changed) {
        fix_changed(true);   // the fix again, with this one in or out
    }
    sync_panel();
    update();
}

QImage DeadPixelView::fixed_frame() const {
    const auto pick = chosen();
    if (frame_.isNull() || pick.empty()) return frame_;
    const int w = frame_.width(), h = frame_.height();
    PlanarBuffer b(3, h, w);
    for (int y = 0; y < h; ++y) {
        const uchar* row = frame_.constScanLine(y);
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) b.at(c, y, x) = row[x * 3 + c] / 255.f;
    }
    fix_dead_pixels(b, pick, src_w_, src_h_);
    QImage out(w, h, QImage::Format_RGB888);
    for (int y = 0; y < h; ++y) {
        uchar* row = out.scanLine(y);
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) row[x * 3 + c] = uchar(std::clamp(int(std::lround(b.at(c, y, x) * 255.f)), 0, 255));
    }
    return out;
}

void DeadPixelView::show_busy(const QString& title) {
    title_ = title;
    samples = {};
    busy_ = true;
    active_ = true;
    pixels_.clear();
    sel_ = -1;
    show();
    sync_panel();
    update();
}

void DeadPixelView::show_result(const QImage& frame, int src_w, int src_h, std::vector<DeadPixel> pixels, int frames_read,
                                bool fixed, const QString& title, const std::vector<DeadPixel>& fixed_list) {
    frame_ = frame.convertToFormat(QImage::Format_RGB888);
    src_w_ = src_w > 0 ? src_w : frame_.width();
    src_h_ = src_h > 0 ? src_h : frame_.height();
    pixels_ = std::move(pixels);
    std::sort(pixels_.begin(), pixels_.end(), [](const DeadPixel& a, const DeadPixel& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
    frames_ = frames_read;
    fixed_ = fixed;
    after_ = fixed;
    busy_ = false;
    title_ = title;
    // In the fix: what is in it now (the fix on), else every spot the finder is sure of.
    include_.assign(pixels_.size(), 0);
    for (std::size_t i = 0; i < pixels_.size(); ++i) {
        const DeadPixel& d = pixels_[i];
        if (fixed && !fixed_list.empty())
            include_[i] = std::any_of(fixed_list.begin(), fixed_list.end(), [&](const DeadPixel& f) { return f.x == d.x && f.y == d.y; });
        else
            include_[i] = fixed || d.doubt == DeadPixelDoubt::None;
    }
    frame_fixed_ = fixed_frame();
    sel_ = pixels_.empty() ? -1 : 0;
    active_ = true;
    align_traces();
    lifted_ = lifted_fixed_ = stands_ = QImage();
    if (mode_ == Mode::StandsOut && ev_stood_.empty()) mode_ = Mode::Picture;
    if (mode_ == Mode::StandsOut) stands_ = stands_out_image();
    if (mode_ == Mode::Lifted) lifted_ = lifted(frame_), lifted_fixed_ = lifted(frame_fixed_);
    play_ = 0;
    last_step_ = 0;
    clock_.start();   // the bubbles open one after another
    if (isVisible()) anim_->start();
    rebuild_rows();
    show();
    sync_panel();
    setFocus();
    update();
}

void DeadPixelView::rebuild_rows() {
    // The list: one row a spot.
    while (QLayoutItem* it = list_layout_->takeAt(0)) {
        if (it->widget()) it->widget()->deleteLater();
        delete it;
    }
    for (std::size_t i = 0; i < pixels_.size() && i < 64; ++i) {
        const DeadPixel& d = pixels_[i];
        auto* b = new QPushButton(list_);
        b->setObjectName(QStringLiteral("deadRow%1").arg(i));
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setIcon(swatch(pixel_colour(d)));
        const bool doubt = d.doubt != DeadPixelDoubt::None;
        b->setText(QStringLiteral("%1 · %2     %3, %4%5").arg(i + 1).arg(QString::fromLatin1(dead_pixel_kind_name(d.kind))).arg(d.x).arg(d.y)
                       .arg(d.by_hand ? QStringLiteral("  · added by hand")
                            : d.frames == 0 && doubt ? QStringLiteral("  · camera profile")
                            : doubt   ? QStringLiteral("  · could be the scene")
                                      : QString()));
        b->setToolTip(d.by_hand ? QStringLiteral("Added by hand: fixed from the pixels around it in every frame")
                                : QStringLiteral("Stood out in %1 of the %2 frames read%3").arg(d.frames).arg(frames_)
                                      .arg(doubt ? QStringLiteral(". ") + QString::fromLatin1(dead_pixel_doubt_text(d.doubt)) : QString()));
        connect(b, &QPushButton::clicked, this, [this, i] { select(int(i)); });
        list_layout_->addWidget(b);
    }
}

bool DeadPixelView::add_at(int fx, int fy) {
    if (busy_ || frame_.isNull() || fx < 0 || fy < 0 || fx >= frame_.width() || fy >= frame_.height()) return false;
    const int w = frame_.width(), h = frame_.height();
    PlanarBuffer b(3, h, w);
    for (int y = 0; y < h; ++y) {
        const uchar* row = frame_.constScanLine(y);
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) b.at(c, y, x) = row[x * 3 + c] / 255.f;
    }
    const QRectF p = picture_rect();
    // About 6 screen pixels round the click, in the frame's pixels (a pixel is hard to hit on a fitted picture).
    const int radius = std::max(3, int(std::ceil(6.0 * w / std::max(1.0, p.width()))));
    auto d = dead_pixel_at(b, fx, fy, radius);
    if (!d) return false;
    // In the source's pixels: the frame on the page may be a fitted preview, then the spot is its one pixel.
    const double sx = double(w) / std::max(1, src_w_), sy = double(h) / std::max(1, src_h_);
    if (std::fabs(sx - 1.0) > 1e-6 || std::fabs(sy - 1.0) > 1e-6) {
        d->x = std::clamp(int(std::floor((d->x + 0.5) / sx)), 0, src_w_ - 1);
        d->y = std::clamp(int(std::floor((d->y + 0.5) / sy)), 0, src_h_ - 1);
        d->mask = kDeadPixelCentre;
    }
    for (std::size_t i = 0; i < pixels_.size(); ++i)   // already listed: that one, ticked
        if (std::abs(pixels_[i].x - d->x) <= 1 && std::abs(pixels_[i].y - d->y) <= 1) {
            select(int(i));
            if (!included(int(i))) set_included(int(i), true);
            return true;
        }
    pixels_.push_back(*d);
    include_.push_back(1);
    traces_.push_back(DeadPixelTrace{});   // added by hand: no evidence from the frames read
    rebuild_rows();
    frame_fixed_ = fixed_frame();
    if (!lifted_.isNull()) lifted_fixed_ = lifted(frame_fixed_);
    if (pixels_changed) pixels_changed(pixels_);
    if (fixed_ && fix_changed) fix_changed(true);   // the fix on: this one in it now
    select(int(pixels_.size()) - 1);
    sync_panel();
    update();
    return true;
}

void DeadPixelView::stop() {
    active_ = false;
    if (anim_) anim_->stop();
    hide();
}

void DeadPixelView::set_after(bool on) {
    after_ = on && !pixels_.empty();
    sync_panel();
    update();
}

void DeadPixelView::select(int i) {
    if (i < 0 || i >= int(pixels_.size())) return;
    sel_ = i;
    sync_panel();
    update();
}

void DeadPixelView::sync_panel() {
    const int n = int(pixels_.size());
    if (modes_) {
        modes_->setVisible(!busy_ && !frame_.isNull());
        mode_stands_->setEnabled(!ev_stood_.empty());
        mode_picture_->setChecked(mode_ == Mode::Picture);
        mode_stands_->setChecked(mode_ == Mode::StandsOut);
        mode_lifted_->setChecked(mode_ == Mode::Lifted);
    }
    if (chart_) {
        chart_->setVisible(trace(sel_) != nullptr);
        if (auto* cap = findChild<QLabel*>(QStringLiteral("deadChartCaption"))) cap->setVisible(trace(sel_) != nullptr);
        chart_->update();
    }
    side_before_->setChecked(!after_);
    side_after_->setChecked(after_);
    sides_->setVisible(!busy_ && n > 0);
    list_->setVisible(!busy_ && n > 0);
    loupes_->setVisible(!busy_ && n > 0 && sel_ >= 0);
    go_->setVisible(!busy_ && n > 0);
    foot_->setVisible(!busy_ && n > 0);
    if (busy_) {
        head_->setText(QStringLiteral("Reading frames…"));
        intro_->setText(QStringLiteral("A sensor's broken pixels sit in the same place in every frame. RUDRA reads a few "
                                       "frames spread over the shot to find them."));
        return;
    }
    if (n == 0 && undecided_) {
        head_->setText(QStringLiteral("Cannot tell on this shot"));
        intro_->setText(QStringLiteral("%1 frames read, but the shot barely moves: every small light in it stays in the same "
                                       "place, as a sensor's broken pixel does, so the finder cannot tell them apart. Try a "
                                       "shot from the same camera that moves, or click a pixel on the picture to add it by "
                                       "hand.").arg(frames_));
        return;
    }
    if (n == 0) {
        head_->setText(QStringLiteral("No dead pixels found"));
        intro_->setText((frames_ >= 3 ? QStringLiteral("%1 frames read: no pixel stays bright, coloured or black in all of them.")
                                            .arg(frames_)
                                      : QStringLiteral("The finder needs a movie or a sequence: one frame cannot tell a "
                                                       "sensor's pixel from a glint in the scene.")) +
                        QStringLiteral(" Click a pixel on the picture to add one by hand."));
        return;
    }
    head_->setText(n == 1 ? QStringLiteral("1 dead pixel found") : QStringLiteral("%1 dead pixels found").arg(n));
    const int doubted = int(std::count_if(pixels_.begin(), pixels_.end(), [](const DeadPixel& d) { return d.doubt != DeadPixelDoubt::None; }));
    const int by_hand = int(std::count_if(pixels_.begin(), pixels_.end(), [](const DeadPixel& d) { return d.by_hand; }));
    if (by_hand == n)
        intro_->setText(QStringLiteral("Added by hand: each is taken from the pixels around it in every frame. Click another "
                                       "pixel on the picture to add it."));
    else if (undecided_)
        intro_->setText(QStringLiteral("Showing the %1 strongest spots. The scene is still, so review each spot before fixing.").arg(n));
    else if (frames_ == 0)
        intro_->setText(QStringLiteral("Saved corrections for this source. Review each spot before changing the selection."));
    else if (doubted == 0)
        intro_->setText(QStringLiteral("Reviewed %1 samples. Check for scene lights before fixing a spot.").arg(frames_));
    else
        intro_->setText(QStringLiteral("%1 frames sampled. %2 spots need review and could be small lights. Check each before fixing.")
                            .arg(frames_).arg(doubted));
    const auto rows = list_->findChildren<QPushButton*>();
    for (auto* b : rows) b->setChecked(b->objectName() == QStringLiteral("deadRow%1").arg(sel_));
    if (sel_ >= 0) {
        const DeadPixel& d = pixels_[std::size_t(sel_)];
        doubt_->setText(QString::fromLatin1(dead_pixel_doubt_text(d.doubt)));
        doubt_->setVisible(d.doubt != DeadPixelDoubt::None);
        {
            const QSignalBlocker quiet(include_box_);
            include_box_->setChecked(included(sel_));
        }
        sel_title_->setText(QStringLiteral("%1 · %2 at %3, %4").arg(sel_ + 1).arg(QString::fromLatin1(dead_pixel_kind_name(d.kind)))
                                .arg(d.x).arg(d.y));
    }
    const int k = int(chosen().size());
    go_->setText(fixed_ ? QStringLiteral("Undo the fix")
                 : k == 0 ? QStringLiteral("Nothing ticked to fix")
                 : k == 1 ? QStringLiteral("Fix 1 pixel in every frame") : QStringLiteral("Fix %1 pixels in every frame").arg(k));
    go_->setEnabled(fixed_ || k > 0);
    go_->setProperty("undo", fixed_);
    go_->style()->unpolish(go_);
    go_->style()->polish(go_);
    loupe_before_->update();
    loupe_after_->update();
}

QRectF DeadPixelView::picture_rect() const {
    // 10 Dec 2026: the views' buttons above the picture, and with evidence the strip under it.
    const double strip = traces_.empty() || std::none_of(traces_.begin(), traces_.end(), [](const DeadPixelTrace& t) {
        return !t.code.empty();
    }) ? 0.0 : kStripH + 10.0;
    const QRectF area(kMargin, kMargin + kModesH, width() - kPanelWidth - 2 * kMargin,
                      height() - kFoot - kMargin - 8 - kModesH - strip);
    if (frame_.isNull() || area.width() <= 0 || area.height() <= 0) return area;
    const double s = std::min(area.width() / frame_.width(), area.height() / frame_.height());
    const QSizeF size(frame_.width() * s, frame_.height() * s);
    return QRectF(area.center() - QPointF(size.width() / 2, size.height() / 2), size);
}

QPointF DeadPixelView::on_screen(const DeadPixel& d) const {
    const QRectF p = picture_rect();
    return {p.left() + (d.x + 0.5) / std::max(1, src_w_) * p.width(), p.top() + (d.y + 0.5) / std::max(1, src_h_) * p.height()};
}

QRectF DeadPixelView::strip_rect() const {
    if (!trace(sel_) && std::none_of(traces_.begin(), traces_.end(), [](const DeadPixelTrace& t) { return !t.code.empty(); }))
        return {};
    const QRectF p = picture_rect();
    const double left = kMargin, right = width() - kPanelWidth - kMargin;
    return QRectF(left, p.bottom() + kFoot + 2, right - left, kStripH);
}

QPointF DeadPixelView::bubble_centre(int i) const {
    if (i < 0 || i >= int(pixels_.size())) return {};
    const QRectF p = picture_rect();
    const QPointF c = on_screen(pixels_[std::size_t(i)]);
    QPointF dir = c - p.center();
    double len = std::hypot(dir.x(), dir.y());
    const double base = len < 1.0 ? -0.6 : std::atan2(dir.y(), dir.x());
    const double reach = 100.0, keep = 62.0;   // from the ring; the bubble's half-size kept inside the picture
    QPointF first;
    for (int k = 0; k < 14; ++k) {
        const double a = base + (k % 2 ? 1 : -1) * ((k + 1) / 2) * 0.42;
        QPointF b(c.x() + std::cos(a) * reach, c.y() + std::sin(a) * reach);
        b.setX(std::clamp(b.x(), p.left() + keep, std::max(p.left() + keep, p.right() - keep)));
        b.setY(std::clamp(b.y(), p.top() + keep, std::max(p.top() + keep, p.bottom() - keep - 22)));
        if (k == 0) first = b;
        bool clear = QLineF(b, c).length() > 50;
        for (int j = 0; j < i && j < kMaxBubbles && clear; ++j) clear = QLineF(b, bubble_centre(j)).length() > 118;
        for (std::size_t j = 0; j < pixels_.size() && clear; ++j) clear = QLineF(b, on_screen(pixels_[j])).length() > 64;
        if (clear) return b;
    }
    return first;
}

QImage DeadPixelView::patch_image(int i, int frame, bool after) const {
    constexpr int n = kDeadPixelPatch, r = kDeadPixelPatch / 2;
    if (i < 0 || i >= int(pixels_.size())) return {};
    if (frame >= 0) {   // from the trace: the frame read `frame`
        const DeadPixelTrace* t = trace(i);
        if (!t || frame >= int(t->patch.size())) return {};
        QImage out(n, n, QImage::Format_RGB888);
        const auto& p = t->patch[std::size_t(frame)];
        for (int y = 0; y < n; ++y) std::memcpy(out.scanLine(y), p.data() + std::size_t(y * n * 3), std::size_t(n * 3));
        return out;
    }
    const QImage& img = mode_ == Mode::Lifted ? (after ? lifted_fixed_ : lifted_) : (after ? frame_fixed_ : frame_);
    if (img.isNull()) return {};
    const DeadPixel& d = pixels_[std::size_t(i)];
    const double sx = src_w_ > 0 ? double(img.width()) / src_w_ : 1.0, sy = src_h_ > 0 ? double(img.height()) / src_h_ : 1.0;
    const int cx = int(std::floor((d.x + 0.5) * sx)), cy = int(std::floor((d.y + 0.5) * sy));
    QImage out(n, n, QImage::Format_RGB888);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            out.setPixelColor(x, y, img.pixelColor(std::clamp(cx + x - r, 0, img.width() - 1), std::clamp(cy + y - r, 0, img.height() - 1)));
    return out;
}

void DeadPixelView::paint_marks(QPainter& g, const QRectF& p, double t) {
    QFont f(QStringLiteral("Geist"));
    f.setPixelSize(11);
    f.setWeight(QFont::DemiBold);
    g.setFont(f);
    auto ease = [](double x) {   // out-back: a little past, then home
        x = std::clamp(x, 0.0, 1.0);
        const double c1 = 1.70158, c3 = c1 + 1;
        return 1 + c3 * std::pow(x - 1, 3) + c1 * std::pow(x - 1, 2);
    };
    for (std::size_t i = 0; i < pixels_.size(); ++i) {
        const QPointF c = on_screen(pixels_[i]);
        const bool sel = int(i) == sel_, in = included(int(i));
        const QColor col = after_ && in ? kOk : !in ? kInk4 : sel ? kAccent : kGold;
        // a ripple from the ring, one after another
        const double ph = std::fmod(t / 2.4 + double(i) * 0.27, 1.0);
        QColor rc = col;
        rc.setAlphaF(float(0.85 * (1.0 - ph)));
        g.setBrush(Qt::NoBrush);
        g.setPen(QPen(rc, 2));
        g.drawEllipse(c, 11 + 26 * ph, 11 + 26 * ph);
        QPen ring(col, 2);
        if (!in) ring.setStyle(Qt::DashLine);   // left out of the fix (could be the scene)
        g.setPen(ring);
        g.drawEllipse(c, 11, 11);
        if (!p.contains(c) || int(i) >= kMaxBubbles) continue;
        const double appear = ease((t - 0.3 - 0.3 * double(i)) / 0.6);
        if (appear <= 0.01) continue;
        const QPointF b = bubble_centre(int(i));
        const double rad = (sel ? 56.0 : 44.0) * std::min(appear, 1.08);
        // the leader, drawn out from the ring to the bubble
        const QLineF full(c, b);
        const double len = full.length();
        if (len > 13 + rad) {
            const QPointF u = (b - c) / len;
            const double reach = 13 + (len - 13 - rad) * std::clamp(appear * 1.4, 0.0, 1.0);
            QColor lc = col;
            lc.setAlphaF(0.8f);
            g.setPen(QPen(lc, 1.5));
            g.drawLine(c + u * 13, c + u * reach);
        }
        // the bubble: the spot's own pixels, 15 x 15, magnified with no smoothing
        const QImage patch = patch_image(int(i), -1, after_ && in);
        g.save();
        QPainterPath clip;
        clip.addEllipse(b, rad, rad);
        g.setClipPath(clip);
        g.setRenderHint(QPainter::SmoothPixmapTransform, false);
        g.fillRect(QRectF(b.x() - rad, b.y() - rad, 2 * rad, 2 * rad), Qt::black);
        if (!patch.isNull()) g.drawImage(QRectF(b.x() - rad, b.y() - rad, 2 * rad, 2 * rad), patch);
        g.restore();
        g.setBrush(Qt::NoBrush);
        g.setPen(QPen(col, sel ? 3 : 2));
        g.drawEllipse(b, rad, rad);
        if (sel) {
            QColor halo = kAccent;
            halo.setAlpha(55);
            g.setPen(QPen(halo, 6));
            g.drawEllipse(b, rad + 5, rad + 5);
        }
        if (appear < 0.6) continue;
        const DeadPixel& d = pixels_[i];
        const QString tag = d.by_hand ? QStringLiteral("%1 · added by hand").arg(QString::fromLatin1(dead_pixel_kind_name(d.kind)))
                                      : QStringLiteral("%1 · %2 of %3").arg(QString::fromLatin1(dead_pixel_kind_name(d.kind)))
                                            .arg(d.frames).arg(frames_);
        const double tw = g.fontMetrics().horizontalAdvance(tag) + 16;
        const QRectF tr(b.x() - tw / 2, b.y() + rad + 7, tw, 20);
        g.setPen(QPen(col, 1));
        g.setBrush(QColor(0, 0, 0, 190));
        g.drawRoundedRect(tr, 5, 5);
        g.setPen(kInk);
        g.drawText(tr, Qt::AlignCenter, tag);
    }
}

void DeadPixelView::paint_strip(QPainter& g, double) {
    const QRectF r = strip_rect();
    if (r.isEmpty()) return;
    g.setPen(Qt::NoPen);
    g.setBrush(QColor(0x1c, 0x1c, 0x1e));
    g.drawRoundedRect(r, 12, 12);
    QFont f(QStringLiteral("Geist"));
    f.setPixelSize(11);
    f.setWeight(QFont::DemiBold);
    g.setFont(f);
    g.setPen(kInk4);
    const DeadPixelTrace* t = trace(sel_);
    const QRectF head(r.left() + 14, r.top() + 8, r.width() - 28, 18);
    if (!t) {
        g.drawText(head, Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("Added by hand"));
        return;
    }
    const DeadPixel& d = pixels_[std::size_t(sel_)];
    const auto label = QStringLiteral("%1  (%2, %3)").arg(QString::fromLatin1(dead_pixel_kind_name(d.kind))).arg(d.x).arg(d.y);
    const int split = std::min(g.fontMetrics().horizontalAdvance(label) + 16, int(head.width() / 2));
    g.drawText(head, Qt::AlignLeft | Qt::AlignVCenter, g.fontMetrics().elidedText(label, Qt::ElideRight, split - 8));
    f.setWeight(QFont::Normal);
    g.setFont(f);
    g.setPen(QColor(0xc4, 0xca, 0xd3));
    const auto hint = d.doubt == DeadPixelDoubt::None ? QStringLiteral("Compare the spot across samples")
                                                     : QStringLiteral("Review before fixing");
    g.drawText(head.adjusted(split, 0, 0, 0), Qt::AlignRight | Qt::AlignVCenter,
               g.fontMetrics().elidedText(hint, Qt::ElideRight, int(head.width()) - split));
    const int n = int(t->patch.size());
    if (n == 0) return;
    const int f0 = std::clamp(play_, 0, n - 1);
    const QColor col = !included(sel_) ? kInk4 : after_ ? kOk : kAccent;
    // the player: the frame read playing now, big
    const double ps = r.height() - 52;
    const QRectF pr(r.left() + 14, r.top() + 32, ps, ps);
    g.setRenderHint(QPainter::SmoothPixmapTransform, false);
    g.drawImage(pr, patch_image(sel_, f0, false));
    g.setBrush(Qt::NoBrush);
    g.setPen(QPen(col, 2));
    g.drawRoundedRect(pr, 4, 4);
    g.setPen(kInk4);
    g.drawText(QRectF(pr.left(), pr.bottom() + 2, pr.width(), 16), Qt::AlignCenter, QStringLiteral("▶ frame %1 of %2").arg(f0 + 1).arg(n));
    // every frame read, side by side, the one playing outlined; a dot under each where it stood out
    const double x0 = pr.right() + 16, avail = r.right() - 14 - x0;
    const int visible = std::clamp(int(avail / 22), 1, n);
    const int start = std::clamp(f0 - visible / 2, 0, n - visible);
    const double cell = std::clamp((avail - 6.0 * (visible - 1)) / visible, 1.0, ps * 0.8);
    for (int i = start; i < start + visible; ++i) {
        const QRectF cr(x0 + (i - start) * (cell + 6), r.top() + 32 + (ps - cell) / 2 - 6, cell, cell);
        g.drawImage(cr, patch_image(sel_, i, false));
        if (i == f0) {
            g.setPen(QPen(col, 2));
            g.setBrush(Qt::NoBrush);
            g.drawRoundedRect(cr.adjusted(-3, -3, 3, 3), 5, 5);
        }
        const QPointF dot(cr.center().x(), cr.bottom() + 12);
        const bool hit = i < int(t->stood.size()) && t->stood[std::size_t(i)];
        g.setPen(hit ? Qt::NoPen : QPen(QColor(0x3a, 0x40, 0x4c), 1));
        g.setBrush(hit ? (included(sel_) ? kGold : kInk4) : QColor(Qt::transparent));
        const double rr = i == f0 ? 4.5 : 3.0;
        g.drawEllipse(dot, rr, rr);
    }
}

void DeadPixelView::paintEvent(QPaintEvent*) {
    QPainter g(this);
    g.fillRect(rect(), kBg);
    const QRectF p = picture_rect();
    const double t = clock_.isValid() ? double(clock_.elapsed()) / 1000.0 : 10.0;
    if (!frame_.isNull()) {
        g.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QImage& shown = mode_ == Mode::StandsOut && !stands_.isNull() ? stands_
                              : mode_ == Mode::Lifted && !lifted_.isNull() ? (after_ ? lifted_fixed_ : lifted_)
                                                                          : (after_ ? frame_fixed_ : frame_);
        g.drawImage(p, shown);
    }
    g.setRenderHint(QPainter::Antialiasing, true);
    paint_marks(g, p, t);
    g.setFont(QFont(QStringLiteral("Geist"), 10));
    g.setPen(kInk4);
    const QString foot = busy_ ? QStringLiteral("%1 · reading frames").arg(title_)
                         : pixels_.empty() ? title_
                         : mode_ == Mode::StandsOut ? QStringLiteral("Stands out: every pixel that stood out from the ring around it, brighter "
                                                                     "the more of the %1 frames read it did").arg(frames_)
                         : mode_ == Mode::Lifted ? QStringLiteral("Lifted +3 stops, as a raised exposure or HDR shadows show it")
                         : after_ ? QStringLiteral("After: every ring's pixel taken from its neighbours")
                                  : QStringLiteral("Click a ring to inspect it or another pixel to add it");
    const QRectF caption(8, p.bottom() + 6, width() - kPanelWidth - 16, kFoot - 6);
    g.drawText(caption, Qt::AlignCenter, g.fontMetrics().elidedText(foot, Qt::ElideRight, int(caption.width())));
    paint_strip(g, t);
}

void DeadPixelView::mousePressEvent(QMouseEvent* e) {
    const QPointF at = e->position();
    for (std::size_t i = 0; i < pixels_.size(); ++i)
        if (QLineF(at, on_screen(pixels_[i])).length() <= 20) {
            select(int(i));
            return;
        }
    for (std::size_t i = 0; i < pixels_.size() && int(i) < kMaxBubbles; ++i)   // 10 Dec 2026: its bubble
        if (picture_rect().contains(on_screen(pixels_[i])) && QLineF(at, bubble_centre(int(i))).length() <= 44) {
            select(int(i));
            return;
        }
    // 5 Dec 2026: anywhere else on the picture, a spot the finder missed, added by hand.
    const QRectF p = picture_rect();
    if (!busy_ && !frame_.isNull() && p.contains(at)) {
        const int fx = int((at.x() - p.left()) / p.width() * frame_.width());
        const int fy = int((at.y() - p.top()) / p.height() * frame_.height());
        if (!add_at(fx, fy))
            QToolTip::showText(e->globalPosition().toPoint(),
                               QStringLiteral("Nothing stands out here: click on the pixel itself (or zoom the window)"), this);
        return;
    }
    QWidget::mousePressEvent(e);
}

void DeadPixelView::resizeEvent(QResizeEvent* e) {
    panel_->setGeometry(width() - kPanelWidth, 0, kPanelWidth, height());
    if (modes_) modes_->move(kMargin, kMargin);
    QWidget::resizeEvent(e);
}

void DeadPixelView::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
        case Qt::Key_Escape:
            stop();
            if (closed) closed();
            return;
        case Qt::Key_Right:
        case Qt::Key_Down:
            select(std::min(sel_ + 1, int(pixels_.size()) - 1));
            return;
        case Qt::Key_Left:
        case Qt::Key_Up:
            select(std::max(sel_ - 1, 0));
            return;
        case Qt::Key_A:
            set_after(!after_);
            return;
        default: QWidget::keyPressEvent(e);
    }
}

}  // namespace rudra::app
