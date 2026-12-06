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
#include <QToolTip>
#include <QSettings>
#include <QSignalBlocker>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace rudra::app {
namespace {
constexpr int kPanelWidth = 360;
constexpr int kMargin = 24;
constexpr int kFoot = 40;
const QColor kBg(0x16, 0x16, 0x16), kInk(0xf5, 0xf5, 0xf5), kInk3(0xa1, 0xa1, 0xa1), kInk4(0x8e, 0x8e, 0x8e);
const QColor kAccent(0x0a, 0x84, 0xff), kGold(0xff, 0x9f, 0x0a), kOk(0x30, 0xd1, 0x58);

const char* kStyle = R"(
#deadPixelsPanel { background: #1c1c1c; border-left: 1px solid #000; }
QScrollArea#deadPixelsPanel > QWidget > QWidget { background: #1c1c1c; }
#deadPixels QPushButton { background: #2a2a2a; color: #f5f5f5; border: 1px solid #3a3a3a; border-radius: 10px;
    padding: 0px 14px; font-family: "Geist"; font-size: 14px; min-height: 40px; }
#deadPixels QPushButton:hover { background: #3a3a3a; }
#deadPixels QPushButton#deadFix { background: #0a84ff; border: 0; color: #ffffff; font-weight: 600; min-height: 44px; }
#deadPixels QPushButton#deadFix:hover { background: #409cff; }
#deadPixels QPushButton#deadFix[undo="true"] { background: #3a3a3c; font-weight: 500; }
#deadPixels QPushButton#deadClose { background: transparent; border: 0; color: #a1a1a1; font-size: 13px; min-height: 28px; padding: 0px 6px; }
#deadPixels QPushButton#deadClose:hover { color: #f5f5f5; }
#deadPixels #deadSides { background: #111113; border-radius: 8px; }
#deadPixels #deadSides QPushButton { background: transparent; border: 0; border-radius: 6px; color: #d1d1d1; font-size: 12px;
    min-height: 28px; padding: 0px 6px; }
#deadPixels #deadSides QPushButton:checked { background: #3a3a3c; color: #f5f5f5; }
#deadPixels #deadList { background: #232325; border-radius: 12px; }
#deadPixels #deadList QPushButton { background: transparent; border: 0; border-bottom: 1px solid #2c2c2e; border-radius: 0px;
    text-align: left; padding: 10px 14px; min-height: 0px; font-size: 13px; }
#deadPixels #deadList QPushButton:checked { background: rgba(10, 132, 255, 0.18); }
#deadPixels #deadLoupes { background: #232325; border-radius: 12px; }
#deadTitle { color: #f5f5f5; font-family: "Geist"; font-size: 20px; font-weight: 600; }
#deadHead { color: #f5f5f5; font-family: "Geist"; font-size: 17px; font-weight: 600; }
#deadIntro, #deadFoot, #deadLoupeCaption { color: #8e8e8e; font-family: "Geist"; font-size: 12px; }
#deadSelTitle { color: #f5f5f5; font-family: "Geist"; font-size: 12px; font-weight: 600; }
#deadDoubt { color: #ff9f0a; font-family: "Geist"; font-size: 12px; }
#deadPixels QCheckBox { color: #d1d1d1; font-family: "Geist"; font-size: 13px; }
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
    auto* title = new QLabel(QStringLiteral("Dead pixels"), content);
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
    v->addStretch(1);

    hide();
}

std::vector<DeadPixel> DeadPixelView::chosen() const {
    std::vector<DeadPixel> out;
    for (std::size_t i = 0; i < pixels_.size(); ++i)
        if (i < include_.size() && include_[i]) out.push_back(pixels_[i]);
    return out;
}

void DeadPixelView::set_included(int i, bool on) {
    if (i < 0 || i >= int(include_.size()) || bool(include_[std::size_t(i)]) == on) return;
    include_[std::size_t(i)] = on;
    frame_fixed_ = fixed_frame();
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
    rebuild_rows();
    frame_fixed_ = fixed_frame();
    if (pixels_changed) pixels_changed(pixels_);
    if (fixed_ && fix_changed) fix_changed(true);   // the fix on: this one in it now
    select(int(pixels_.size()) - 1);
    sync_panel();
    update();
    return true;
}

void DeadPixelView::stop() {
    active_ = false;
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
    else if (doubted == 0)
        intro_->setText(QStringLiteral("They sit in the same place in every frame (%1 read), so they come from the camera's "
                                       "sensor, not the scene.").arg(frames_));
    else if (doubted == n)
        intro_->setText(QStringLiteral("They sit in the same place in every frame (%1 read), but so does the scene around them: "
                                       "they could be small lights in it. Look at each one and tick Fix this one for those "
                                       "that are the sensor's.").arg(frames_));
    else
        intro_->setText(QStringLiteral("They sit in the same place in every frame (%1 read). %2 marked could be small lights in "
                                       "the scene: look at each and tick Fix this one for those that are the sensor's.")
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
    const QRectF area(kMargin, kMargin, width() - kPanelWidth - 2 * kMargin, height() - kFoot - kMargin - 8);
    if (frame_.isNull() || area.width() <= 0 || area.height() <= 0) return area;
    const double s = std::min(area.width() / frame_.width(), area.height() / frame_.height());
    const QSizeF size(frame_.width() * s, frame_.height() * s);
    return QRectF(area.center() - QPointF(size.width() / 2, size.height() / 2), size);
}

QPointF DeadPixelView::on_screen(const DeadPixel& d) const {
    const QRectF p = picture_rect();
    return {p.left() + (d.x + 0.5) / std::max(1, src_w_) * p.width(), p.top() + (d.y + 0.5) / std::max(1, src_h_) * p.height()};
}

void DeadPixelView::paintEvent(QPaintEvent*) {
    QPainter g(this);
    g.fillRect(rect(), kBg);
    const QRectF p = picture_rect();
    if (!frame_.isNull()) {
        g.setRenderHint(QPainter::SmoothPixmapTransform, true);
        g.drawImage(p, after_ ? frame_fixed_ : frame_);
    }
    g.setRenderHint(QPainter::Antialiasing, true);
    QFont f(QStringLiteral("Geist"));
    f.setPixelSize(11);
    f.setWeight(QFont::DemiBold);
    g.setFont(f);
    for (std::size_t i = 0; i < pixels_.size(); ++i) {
        const QPointF c = on_screen(pixels_[i]);
        const bool sel = int(i) == sel_;
        if (!after_) {   // the pixel itself, a few screen pixels so it can be seen at this size
            g.setPen(Qt::NoPen);
            g.setBrush(pixel_colour(pixels_[i]));
            g.drawRect(QRectF(c.x() - 1.5, c.y() - 1.5, 3, 3));
        }
        g.setBrush(Qt::NoBrush);
        const bool in = included(int(i));
        QPen ring(sel ? kAccent : !in ? kInk4 : after_ ? kOk : kGold, 2);
        if (!in) ring.setStyle(Qt::DashLine);   // left out of the fix (could be the scene)
        g.setPen(ring);
        g.drawEllipse(c, 17, 17);
        const QString tag = QStringLiteral("%1 · %2").arg(i + 1).arg(QString::fromLatin1(dead_pixel_kind_name(pixels_[i].kind)));
        const QRectF tr(c.x() + 24, c.y() - 10, g.fontMetrics().horizontalAdvance(tag) + 14, 20);
        g.setPen(Qt::NoPen);
        g.setBrush(QColor(0, 0, 0, 180));
        g.drawRoundedRect(tr, 5, 5);
        g.setPen(kInk);
        g.drawText(tr, Qt::AlignCenter, tag);
    }
    g.setFont(QFont(QStringLiteral("Geist"), 10));
    g.setPen(kInk4);
    const QString foot = busy_ ? QStringLiteral("%1 · reading frames").arg(title_)
                         : pixels_.empty() ? title_
                         : after_ ? QStringLiteral("After: every ring's pixel taken from its neighbours")
                                  : QStringLiteral("Before: click a ring, or a row on the right, to look closer; click any other "
                                                   "pixel to add it");
    g.drawText(QRectF(0, p.bottom() + 8, width() - kPanelWidth, kFoot), Qt::AlignCenter, foot);
}

void DeadPixelView::mousePressEvent(QMouseEvent* e) {
    const QPointF at = e->position();
    for (std::size_t i = 0; i < pixels_.size(); ++i)
        if (QLineF(at, on_screen(pixels_[i])).length() <= 20) {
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
