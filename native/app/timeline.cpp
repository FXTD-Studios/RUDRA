// The timeline (1.5, 4 Dec 2026, compact viewer-style): ScrubBar and ShuttleMeter (widgets.hpp).
#include "widgets.hpp"

#include <QContextMenuEvent>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>

#include "theme.hpp"

namespace rudra::app {

namespace {

constexpr double kRuler = 24, kFilm = 72, kLane = 5, kLaneGap = 2, kGap = 4, kCacheBar = 14, kGraphTop = 16;
constexpr double kHandle = 5;   // px either side of an in or out edge that grabs it

QColor tok(const char* name) { return theme_colour(QString::fromLatin1(name)); }

// The marker colours a colorist and an editor share (Resolve's), in a menu's order.
const std::vector<std::pair<QString, QColor>>& marker_colours() {
    static const std::vector<std::pair<QString, QColor>> c = {
        {QStringLiteral("Blue"), QColor(0x0a, 0x84, 0xff)},   {QStringLiteral("Orange"), QColor(0xff, 0x9f, 0x0a)},
        {QStringLiteral("Red"), QColor(0xff, 0x45, 0x3a)},    {QStringLiteral("Green"), QColor(0x30, 0xd1, 0x58)},
        {QStringLiteral("Purple"), QColor(0xbf, 0x5a, 0xf2)}, {QStringLiteral("Yellow"), QColor(0xff, 0xd6, 0x0a)}};
    return c;
}

}  // namespace

QString ScrubBar::timecode(int frame, double fps) {
    const long long rate = std::max(1LL, (long long)std::llround(fps > 0 ? fps : 24.0));
    const long long f = (long long)std::max(0, frame) + rate * 3600;
    auto pad = [](long long v) { return QString::number(v).rightJustified(2, '0'); };
    return pad((f / (rate * 3600)) % 24) + ":" + pad((f / (rate * 60)) % 60) + ":" + pad((f / rate) % 60) + ":" + pad(f % rate);
}

ScrubBar::ScrubBar(QWidget* parent) : QWidget(parent) {
    setObjectName("scrub");
    setMinimumHeight(58);
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true);   // 1.3.2: the frame under the pointer, before a click
    setFocusPolicy(Qt::ClickFocus);   // 1.5: a click gives it the keys (I, O, M, J, K, L...)
}

std::vector<ScrubBar::Row> ScrubBar::rows() const {
    std::vector<Row> r;
    if (compact_) {
        const double lane = 6, gap = 4;
        r.push_back({"ruler", 0, 18});
        const double pic = std::max(20.0, height() - 18 - lane - gap);
        r.push_back({"picture", 18, pic});
        r.push_back({"lane", 18 + pic + gap, lane});
        return r;
    }
    // ruler (markers flag on it), the filmstrip, then a thin lane for each analysis shown
    r.push_back({"ruler", 0, kRuler});
    double y = kRuler + kGap;
    const double film = std::max(24.0, std::min(kFilm, height() - y - 4 * (kLane + kLaneGap) - kGap));
    r.push_back({"picture", y, film});
    y += film + kGap;
    for (const auto& [key, f] : {std::pair{"highlights", Highlights}, std::pair{"shadows", Shadows}, std::pair{"aifill", AiFill},
                                 std::pair{"cache", Cached}})
        if (lanes_shown_ & f) {
            r.push_back({key, y, kLane});
            y += kLane + kLaneGap;
        }
    return r;
}

double ScrubBar::x_of(double frame) const {
    if (count_ <= 1 || vb_ <= va_) return 0.0;
    return (frame - va_) / (vb_ - va_) * double(width() - 1);
}

int ScrubBar::frame_at(double x) const {
    if (count_ <= 1 || width() <= 1) return 0;
    const double f = va_ + std::clamp(x / double(width() - 1), 0.0, 1.0) * (vb_ - va_);
    return std::clamp(int(std::lround(f)), 0, count_ - 1);
}

void ScrubBar::set_position(double f) {
    pos_ = std::clamp(f, 0.0, 1.0);
    // A zoomed view follows the playhead off its edge, as an editor's page-scrolls.
    if (zoomed() && count_ > 1) {
        const double p = pos_ * (count_ - 1);
        const double span = vb_ - va_;
        if (p > vb_) va_ = p - span * 0.1, vb_ = va_ + span;
        else if (p < va_) va_ = p - span * 0.1, vb_ = va_ + span;
        clamp_view();
    }
    update();
}

void ScrubBar::set_count(int n) {
    count_ = std::max(0, n);
    thumbs_.assign(std::size_t(count_), QImage());
    flags_.assign(std::size_t(count_), 0);
    clipped_.assign(std::size_t(count_), std::numeric_limits<float>::quiet_NaN());
    crushed_.assign(std::size_t(count_), std::numeric_limits<float>::quiet_NaN());
    markers_.clear();
    keys_.clear();
    in_ = out_ = hover_ = selected_marker_ = -1;
    fit();
}

void ScrubBar::set_keys(std::vector<int> frames) {
    std::sort(frames.begin(), frames.end());
    if (frames == keys_) return;
    keys_ = std::move(frames);
    update();
}

void ScrubBar::set_thumb(int frame, const QImage& small) {
    if (frame < 0 || frame >= count_) return;
    thumbs_[std::size_t(frame)] = small;
    update();
}

void ScrubBar::set_lane(int frame, Lane l) {
    if (frame < 0 || frame >= count_) return;
    std::uint8_t& f = flags_[std::size_t(frame)];
    f &= std::uint8_t(~(Highlights | Shadows));
    if (l == Lane::Highlights) f |= Highlights;
    else if (l == Lane::Shadows) f |= Shadows;
    update();
}

ScrubBar::Lane ScrubBar::lane(int frame) const {
    if (frame < 0 || frame >= count_) return Lane::None;
    const std::uint8_t f = flags_[std::size_t(frame)];
    return (f & Highlights) ? Lane::Highlights : (f & Shadows) ? Lane::Shadows : Lane::None;
}

void ScrubBar::set_measure(int frame, double clipped_pct, double crushed_pct) {
    if (frame < 0 || frame >= count_) return;
    clipped_[std::size_t(frame)] = float(std::clamp(clipped_pct, 0.0, 100.0));
    crushed_[std::size_t(frame)] = float(std::clamp(crushed_pct, 0.0, 100.0));
    update();
}

double ScrubBar::clipped_at(int frame) const {
    return frame >= 0 && frame < count_ ? double(clipped_[std::size_t(frame)]) : std::numeric_limits<double>::quiet_NaN();
}

double ScrubBar::crushed_at(int frame) const {
    return frame >= 0 && frame < count_ ? double(crushed_[std::size_t(frame)]) : std::numeric_limits<double>::quiet_NaN();
}

void ScrubBar::set_flag(int frame, Flag fl, bool on) {
    if (frame < 0 || frame >= count_) return;
    std::uint8_t& f = flags_[std::size_t(frame)];
    const std::uint8_t was = f;
    f = on ? std::uint8_t(f | fl) : std::uint8_t(f & ~fl);
    if (f != was) update();
}

bool ScrubBar::has(int frame, Flag fl) const {
    return frame >= 0 && frame < count_ && (flags_[std::size_t(frame)] & fl) != 0;
}

void ScrubBar::set_lane_visible(Flag f, bool on) {
    lanes_shown_ = on ? std::uint8_t(lanes_shown_ | f) : std::uint8_t(lanes_shown_ & ~f);
    update();
}

void ScrubBar::set_compact(bool on) {
    compact_ = on;
    update();
}

void ScrubBar::set_in_out(int in, int out) {
    in_ = in >= 0 && in < count_ ? in : -1;
    out_ = out >= 0 && out < count_ ? out : -1;
    if (in_ >= 0 && out_ >= 0 && out_ < in_) std::swap(in_, out_);
    update();
}

void ScrubBar::set_markers(std::vector<Marker> m) {
    markers_ = std::move(m);
    std::sort(markers_.begin(), markers_.end(), [](const Marker& a, const Marker& b) { return a.frame < b.frame; });
    if (selected_marker_ >= int(markers_.size())) selected_marker_ = -1;
    update();
}

void ScrubBar::fit() {
    va_ = 0.0;
    vb_ = std::max(0, count_ - 1);
    update();
    if (view_changed) view_changed();
}

void ScrubBar::clamp_view() {
    const double n = std::max(0, count_ - 1);
    double span = std::clamp(vb_ - va_, std::min(n, 8.0), n);
    if (va_ < 0) va_ = 0;
    if (va_ + span > n) va_ = n - span;
    if (va_ < 0) va_ = 0;
    vb_ = va_ + span;
}

void ScrubBar::set_zoom(double shown, double around) {
    if (count_ <= 1) return;
    const double n = count_ - 1;
    const double c = around >= 0 ? around : pos_ * n;
    const double span = std::clamp(shown, std::min(n, 8.0), n);
    // Keep `around` where it is on screen.
    const double t = vb_ > va_ ? std::clamp((c - va_) / (vb_ - va_), 0.0, 1.0) : 0.5;
    va_ = c - t * span;
    vb_ = va_ + span;
    clamp_view();
    update();
    if (view_changed) view_changed();
}

void ScrubBar::zoom_by(double factor, double around) { set_zoom((vb_ - va_) / std::max(factor, 1e-3), around); }

int ScrubBar::marker_at(const QPointF& p) const {
    // A marker is picked by its flag on the ruler, or its dot at the graph's top.
    bool in_band = false;
    for (const Row& r : rows()) {
        const QLatin1String k(r.key);
        if (k == QLatin1String("ruler") && p.y() >= r.y && p.y() <= r.y + r.h) in_band = true;
        if (k == QLatin1String("graph") && p.y() >= r.y - 6 && p.y() <= r.y + 14) in_band = true;
    }
    if (!in_band) return -1;
    int best = -1;
    double bd = 7.0;
    for (int i = 0; i < int(markers_.size()); ++i) {
        const double d = std::fabs(x_of(markers_[std::size_t(i)].frame) - p.x());
        if (d < bd) bd = d, best = i;
    }
    return best;
}

void ScrubBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double W = width();
    const QColor well = tok("scope-plot"), line = tok("raise"), ink3 = tok("ink-3"), ink2 = tok("ink-2");
    const QColor head = tok("playhead"), gold = tok("gold"), blue = tok("accent"), violet = tok("violet"), ok = tok("ok");
    QFont small = font();
    small.setPixelSize(10);
    QFont mono(QStringLiteral("Geist Mono"));
    mono.setPixelSize(10);
    const auto rs = rows();
    auto row = [&](const char* key) -> const Row* {
        for (const Row& r : rs)
            if (QLatin1String(r.key) == QLatin1String(key)) return &r;
        return nullptr;
    };
    const double n = std::max(1, count_ - 1);
    const double ppf = count_ > 1 ? (W - 1) / (vb_ - va_) : W;   // px per frame
    const Row* ruler = row("ruler");
    const Row* graph = row("graph");
    const Row* pic = row("picture");
    const Row* lane = row("lane");
    const double bottom = [&] {
        double b = 0;
        for (const Row& r : rs) b = std::max(b, r.y + r.h);
        return b;
    }();
    const double body_top = ruler ? ruler->y + ruler->h : 0;

    // ── ruler ──
    if (ruler) {
        p.setPen(QPen(line, 1));
        p.drawLine(QPointF(0, ruler->y + ruler->h - 0.5), QPointF(W, ruler->y + ruler->h - 0.5));
        if (count_ > 1) {
            // Minor ticks at least 6 px apart, labels at least 90 px apart, on steps a timecode reads cleanly.
            const int rate = std::max(1, int(std::lround(fps_)));
            const std::vector<int> steps = {1, 2, 3, 6, std::max(1, rate / 2), rate, 2 * rate, 5 * rate, 10 * rate,
                                            30 * rate, 60 * rate, 300 * rate, 600 * rate};
            int minor = steps.back(), major = steps.back();
            for (int s : steps)
                if (s * ppf >= 6) {
                    minor = s;
                    break;
                }
            for (int s : steps)
                if (s * ppf >= 90 && s % minor == 0) {
                    major = s;
                    break;
                }
            const int f0 = std::max(0, int(std::floor(va_ / minor)) * minor), f1 = std::min(count_ - 1, int(std::ceil(vb_)));
            p.setFont(mono);
            for (int f = f0; f <= f1; f += minor) {
                const double x = x_of(f);
                const bool big = f % major == 0;
                const bool mid = !big && (f % rate == 0 || (minor == 1 && f % 6 == 0));
                const double h = big ? ruler->h * 0.55 : mid ? ruler->h * 0.32 : ruler->h * 0.15;
                p.setPen(QPen(big ? ink3 : tok("raise-2"), 1));
                p.drawLine(QPointF(x + 0.5, ruler->y + ruler->h - h), QPointF(x + 0.5, ruler->y + ruler->h));
                if (big && !compact_) {
                    p.setPen(tok("ink-4"));
                    p.drawText(QPointF(x + 4, ruler->y + 10), f % rate == 0 ? timecode(f, fps_) : QStringLiteral("+%1").arg(f % rate));
                }
            }
            // a zoomed view: where it is in the shot, a thin bar along the ruler's foot
            if (zoomed()) {
                p.setPen(Qt::NoPen);
                p.setBrush(tok("card"));
                p.drawRect(QRectF(0, ruler->y + ruler->h - 3, W, 2));
                p.setBrush(ink2);
                p.drawRect(QRectF(va_ / n * W, ruler->y + ruler->h - 3, std::max(4.0, (vb_ - va_) / n * W), 2));
            }
        }
    }

    // ── graph: the analysis over the shot ──
    if (graph) {
        const QRectF box(0, graph->y, W, graph->h);
        QPainterPath boxp;
        boxp.addRoundedRect(box, 6, 6);
        p.fillPath(boxp, well);
        p.save();
        p.setClipPath(boxp);
        const double plot_top = box.top() + kGraphTop, plot_bot = box.bottom() - kCacheBar - 4;
        // the scale: 16 % unless the shot goes higher, then the next multiple of 4 above it
        double peak = 0;
        for (int f = 0; f < count_; ++f) {
            if (lane_visible(Highlights) && !std::isnan(clipped_[std::size_t(f)])) peak = std::max(peak, double(clipped_[std::size_t(f)]));
            if (lane_visible(Shadows) && !std::isnan(crushed_[std::size_t(f)])) peak = std::max(peak, double(crushed_[std::size_t(f)]));
        }
        const double scale = std::min(100.0, std::max(16.0, std::ceil(peak * 1.1 / 4.0) * 4.0));
        auto y_of = [&](double pct) { return plot_top + (1.0 - pct / scale) * (plot_bot - plot_top); };
        // AI fill: a band over the frames the fill made
        if (lane_visible(AiFill) && count_ > 0) {
            const int f0 = std::max(0, int(std::floor(va_)) - 1), f1 = std::min(count_ - 1, int(std::ceil(vb_)) + 1);
            int run = -1;
            QColor band = violet;
            band.setAlpha(36);
            for (int f = f0; f <= f1 + 1; ++f) {
                const bool on = f <= f1 && (flags_[std::size_t(f)] & AiFill);
                if (on && run < 0) run = f;
                if (!on && run >= 0) {
                    const double x0 = count_ > 1 ? x_of(run - 0.5) : 0, x1 = count_ > 1 ? x_of(f - 0.5) : W;
                    p.fillRect(QRectF(x0, box.top(), x1 - x0, plot_bot - box.top() + 4), band);
                    p.setPen(QPen(violet, 1, Qt::DashLine));
                    p.drawLine(QPointF(x0, box.top()), QPointF(x0, plot_bot + 4));
                    p.drawLine(QPointF(x1, box.top()), QPointF(x1, plot_bot + 4));
                    p.setFont(small);
                    p.setPen(violet);
                    if (x1 - x0 > 40) p.drawText(QPointF(x0 + 6, box.top() + 12), QStringLiteral("AI fill"));
                    run = -1;
                }
            }
        }
        // the grid: 0, 1/4 ... of the scale
        p.setFont(mono);
        for (int i = 0; i <= 4; ++i) {
            const double pct = scale * i / 4.0, y = std::round(y_of(pct)) + 0.5;
            p.setPen(QPen(QColor(0x24, 0x24, 0x24), 1));
            p.drawLine(QPointF(0, y), QPointF(W, y));
            p.setPen(tok("ink-4"));
            p.setFont(small);
            if (i > 0) p.drawText(QPointF(4, y - 3), QStringLiteral("%1 %").arg(pct, 0, 'f', 0));
        }
        // the curves: measured frames joined, a gap where frames are not measured yet
        auto curve = [&](const std::vector<float>& v, const QColor& c, double w) {
            if (count_ <= 0) return;
            const int f0 = std::max(0, int(std::floor(va_)) - 1), f1 = std::min(count_ - 1, int(std::ceil(vb_)) + 1);
            QPainterPath path;
            bool open = false;
            int lone = -1, run_len = 0;
            for (int f = f0; f <= f1; ++f) {
                const float val = v[std::size_t(f)];
                if (std::isnan(val)) {
                    if (open && run_len == 1) lone = f - 1;
                    open = false;
                    if (lone >= 0) {
                        p.setPen(Qt::NoPen);
                        p.setBrush(c);
                        p.drawEllipse(QPointF(x_of(lone), y_of(v[std::size_t(lone)])), w + 0.6, w + 0.6);
                        lone = -1;
                    }
                    continue;
                }
                const QPointF pt(count_ > 1 ? x_of(f) : W / 2, y_of(val));
                if (!open) {
                    path.moveTo(pt);
                    open = true;
                    run_len = 1;
                } else {
                    path.lineTo(pt);
                    ++run_len;
                }
            }
            if (open && run_len == 1) {   // a single measured frame: a dot
                const int f = f1;
                p.setPen(Qt::NoPen);
                p.setBrush(c);
                p.drawEllipse(QPointF(count_ > 1 ? x_of(f) : W / 2, y_of(v[std::size_t(f)])), w + 0.6, w + 0.6);
            }
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(c, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(path);
        };
        if (lane_visible(Shadows)) curve(crushed_, blue, 1.6);
        if (lane_visible(Highlights)) curve(clipped_, gold, 1.8);
        // the cache: a bar at the foot
        const QRectF foot(0, box.bottom() - kCacheBar, W, kCacheBar);
        p.fillRect(foot, tok("panel-2"));
        if (lane_visible(Cached) && count_ > 0) {
            p.setPen(Qt::NoPen);
            p.setBrush(ok);
            const int f0 = std::max(0, int(std::floor(va_)) - 1), f1 = std::min(count_ - 1, int(std::ceil(vb_)) + 1);
            int run = -1;
            for (int f = f0; f <= f1 + 1; ++f) {
                const bool on = f <= f1 && (flags_[std::size_t(f)] & Cached);
                if (on && run < 0) run = f;
                if (!on && run >= 0) {
                    const double x0 = count_ > 1 ? x_of(run - 0.5) : 0, x1 = count_ > 1 ? x_of(f - 0.5) : W;
                    p.drawRoundedRect(QRectF(std::max(0.0, x0), foot.top() + 5, std::max(2.0, std::min(W, x1) - std::max(0.0, x0)), 4), 2, 2);
                    run = -1;
                }
            }
        }
        // nothing measured yet: say how it fills
        bool any = false;
        for (int f = 0; f < count_ && !any; ++f) any = !std::isnan(clipped_[std::size_t(f)]);
        if (!any && count_ > 0 && (lane_visible(Highlights) || lane_visible(Shadows))) {
            p.setFont(small);
            p.setPen(tok("ink-4"));
            p.drawText(QRectF(0, plot_top, W, plot_bot - plot_top), Qt::AlignCenter,
                       QStringLiteral("Clipped and crushed are drawn here as frames are shown: play the shot to measure it"));
        }
        p.restore();
    }

    // ── markers: a dot at the graph's top (a flag on the ruler in Simple), a dashed line down ──
    for (int i = 0; i < int(markers_.size()); ++i) {
        const Marker& m = markers_[std::size_t(i)];
        const double x = x_of(m.frame);
        if (x < -6 || x > W + 6) continue;
        const bool sel = i == selected_marker_;
        if (graph) {
            QColor c = m.colour;
            c.setAlpha(150);
            p.setPen(QPen(c, 1, Qt::DashLine));
            p.drawLine(QPointF(x, graph->y + 4), QPointF(x, graph->y + graph->h - kCacheBar));
            p.setPen(sel ? QPen(Qt::white, 1.5) : Qt::NoPen);
            p.setBrush(m.colour);
            p.drawEllipse(QPointF(x, graph->y + 1), 5, 5);
        } else if (ruler) {
            QPainterPath flag;
            flag.moveTo(x - 4, ruler->y + 2);
            flag.lineTo(x + 4, ruler->y + 2);
            flag.lineTo(x + 4, ruler->y + 8);
            flag.lineTo(x, ruler->y + 11);
            flag.lineTo(x - 4, ruler->y + 8);
            flag.closeSubpath();
            p.setPen(sel ? QPen(Qt::white, 1.5) : Qt::NoPen);
            p.setBrush(m.colour);
            p.drawPath(flag);
        }
    }

    // ── Reflection keys (1.5, 10 Dec 2026): a small diamond on the ruler's foot at each key ──
    if (ruler && !keys_.empty()) {
        p.save();
        p.setPen(QPen(QColor(0, 0, 0, 180), 1.0));
        p.setBrush(QColor(64, 156, 255));
        const double y = ruler->y + ruler->h - 5.5;
        for (int f : keys_) {
            const double x0 = x_of(f);
            if (x0 < -6 || x0 > W + 6) continue;
            const double x = std::clamp(x0, 5.0, W - 5.0);   // a key on the first or last frame shows whole
            QPainterPath d;
            d.moveTo(x, y - 4.5);
            d.lineTo(x + 4.5, y);
            d.lineTo(x, y + 4.5);
            d.lineTo(x - 4.5, y);
            d.closeSubpath();
            p.drawPath(d);
        }
        p.restore();
    }

    // ── filmstrip ──
    if (pic) {
        const QRectF strip(0, pic->y, W, pic->h);
        QPainterPath wellp;
        wellp.addRoundedRect(strip, 4, 4);
        p.fillPath(wellp, QColor(0x0a, 0x0a, 0x0a));
        if (count_ > 0) {
            p.save();
            p.setClipPath(wellp);
            const double cell_w = std::max(48.0, pic->h * 16.0 / 9.0);
            const int cells = std::max(1, int(std::ceil(W / cell_w)));
            const double cw = W / cells;
            for (int c = 0; c < cells; ++c) {
                const int f = count_ > 1 ? std::clamp(int(std::lround(va_ + (c + 0.5) / cells * (vb_ - va_))), 0, count_ - 1) : 0;
                const QImage* img = nullptr;
                for (int d = 0; d < count_ && !img; ++d) {
                    for (int g : {f - d, f + d})
                        if (g >= 0 && g < count_ && !thumbs_[std::size_t(g)].isNull()) {
                            img = &thumbs_[std::size_t(g)];
                            break;
                        }
                    if (d > std::max(2, int((vb_ - va_) / cells) + 1)) break;
                }
                const QRectF cell(c * cw, pic->y, cw - (c + 1 < cells ? 1.0 : 0.0), pic->h);
                if (img) {
                    const double s = std::max(cell.width() / img->width(), cell.height() / img->height());
                    const QSizeF sz(img->width() * s, img->height() * s);
                    p.save();
                    p.setClipRect(cell, Qt::IntersectClip);
                    p.drawImage(QRectF(cell.center() - QPointF(sz.width() / 2, sz.height() / 2), sz), *img);
                    p.restore();
                } else {
                    p.fillRect(cell, palette().color(QPalette::Button));
                }
            }
            p.restore();
        }
    }

    // ── the analysis lanes: clipped highlights, crushed shadows, AI fill, cache ──
    auto lane_row = [&](const char* key, Flag fl, const QColor& c) {
        const Row* r = row(key);
        if (!r || count_ <= 0) return;
        p.setPen(Qt::NoPen);
        p.setBrush(tok("card"));
        p.drawRoundedRect(QRectF(0, r->y, W, r->h), 2, 2);
        p.setBrush(c);
        const int f0 = std::max(0, int(std::floor(va_)) - 1), f1 = std::min(count_ - 1, int(std::ceil(vb_)) + 1);
        int run = -1;
        for (int f = f0; f <= f1 + 1; ++f) {
            const bool on = f <= f1 && (flags_[std::size_t(f)] & fl);
            if (on && run < 0) run = f;
            if (!on && run >= 0) {
                const double x0 = count_ > 1 ? x_of(run - 0.5) : 0, x1 = count_ > 1 ? x_of(f - 0.5) : W;
                p.drawRoundedRect(QRectF(std::max(0.0, x0), r->y, std::max(2.0, std::min(W, x1) - std::max(0.0, x0)), r->h), 2, 2);
                run = -1;
            }
        }
    };
    lane_row("highlights", Highlights, gold);
    lane_row("shadows", Shadows, blue);
    lane_row("aifill", AiFill, violet);
    {   // the cache lane: on disk dim, in RAM solid
        QColor disk = ok;
        disk.setAlpha(105);
        if (lanes_shown_ & Cached) {
            const Row* r = row("cache");
            if (r && count_ > 0) {
                p.setPen(Qt::NoPen);
                p.setBrush(tok("card"));
                p.drawRoundedRect(QRectF(0, r->y, W, r->h), 2, 2);
            }
        }
        auto runs = [&](Flag fl, const QColor& c) {
            const Row* r = row("cache");
            if (!r || count_ <= 0) return;
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            const int f0 = std::max(0, int(std::floor(va_)) - 1), f1 = std::min(count_ - 1, int(std::ceil(vb_)) + 1);
            int run = -1;
            for (int f = f0; f <= f1 + 1; ++f) {
                const bool on = f <= f1 && (flags_[std::size_t(f)] & fl);
                if (on && run < 0) run = f;
                if (!on && run >= 0) {
                    const double x0 = count_ > 1 ? x_of(run - 0.5) : 0, x1 = count_ > 1 ? x_of(f - 0.5) : W;
                    p.drawRoundedRect(QRectF(std::max(0.0, x0), r->y, std::max(2.0, std::min(W, x1) - std::max(0.0, x0)), r->h), 2, 2);
                    run = -1;
                }
            }
        };
        runs(DiskCached, disk);
        runs(Cached, ok);
    }

    // ── Simple's one lane: highlights gold, shadows violet, as before ──
    if (lane && count_ > 0) {
        p.setPen(Qt::NoPen);
        p.setBrush(palette().color(QPalette::Button));
        p.drawRoundedRect(QRectF(0, lane->y, W, lane->h), 3, 3);
        for (int f = 0; f < count_; ++f) {
            const std::uint8_t fl = flags_[std::size_t(f)];
            if (!(fl & (Highlights | Shadows))) continue;
            p.setBrush((fl & Highlights) ? gold : violet);
            p.drawRect(QRectF(x_of(f - 0.5), lane->y, std::max(1.5, ppf), lane->h));
        }
    }

    // ── in / out: what is outside dimmed (graph and filmstrip), the edges in gold on the filmstrip ──
    if (count_ > 1 && (in_ >= 0 || out_ >= 0)) {
        const QColor dim(0, 0, 0, 128);
        for (const Row* r : {graph, pic, lane}) {
            if (!r) continue;
            if (in_ >= 0) {
                const double x = x_of(in_ - 0.5);
                if (x > 0) p.fillRect(QRectF(0, r->y, x, r->h), dim);
            }
            if (out_ >= 0) {
                const double x = x_of(out_ + 0.5);
                if (x < W) p.fillRect(QRectF(x, r->y, W - x, r->h), dim);
            }
        }
        const Row* edge = pic ? pic : lane;
        const double top = graph ? graph->y : body_top;
        if (in_ >= 0) {
            const double x = x_of(in_ - 0.5);
            if (edge) p.fillRect(QRectF(x, edge->y - 2, 4, edge->h + 4), gold);
            p.setPen(QPen(QColor(gold.red(), gold.green(), gold.blue(), 120), 1));
            p.drawLine(QPointF(x + 0.5, top), QPointF(x + 0.5, edge ? edge->y : bottom));
        }
        if (out_ >= 0) {
            const double x = x_of(out_ + 0.5);
            if (edge) p.fillRect(QRectF(x - 4, edge->y - 2, 4, edge->h + 4), gold);
            p.setPen(QPen(QColor(gold.red(), gold.green(), gold.blue(), 120), 1));
            p.drawLine(QPointF(x - 0.5, top), QPointF(x - 0.5, edge ? edge->y : bottom));
        }
    }

    // ── hover line ──
    if (hover_ >= 0 && count_ > 1 && !compact_) {
        const double x = x_of(hover_);
        p.setPen(QPen(QColor(255, 255, 255, 60), 1));
        p.drawLine(QPointF(x + 0.5, body_top), QPointF(x + 0.5, bottom));
    }

    // ── playhead, and its readout in the graph ──
    {
        const int cur = count_ > 1 ? int(std::lround(pos_ * n)) : 0;
        const double x = count_ > 1 ? x_of(pos_ * n) : 0.0;
        if (x >= -2 && x <= W + 2) {
            p.fillRect(QRectF(x - 1, ruler ? ruler->y : 0, 2, bottom - (ruler ? ruler->y : 0)), head);
            if (ruler) {
                QPainterPath tri;
                tri.moveTo(x - 6, ruler->y);
                tri.lineTo(x + 6, ruler->y);
                tri.lineTo(x, ruler->y + 9);
                tri.closeSubpath();
                p.setPen(Qt::NoPen);
                p.setBrush(head);
                p.drawPath(tri);
            }
        }
        if (graph && count_ > 0 && x >= -2 && x <= W + 2) {
            QStringList lines;
            std::vector<QColor> dots;
            lines << QStringLiteral("frame %1").arg(cur + 1);
            dots.push_back(QColor());
            const double c = clipped_at(cur), s = crushed_at(cur);
            if (lane_visible(Highlights)) {
                lines << (std::isnan(c) ? QStringLiteral("clipped —") : QStringLiteral("clipped %1 %").arg(c, 0, 'f', 1));
                dots.push_back(gold);
            }
            if (lane_visible(Shadows)) {
                lines << (std::isnan(s) ? QStringLiteral("crushed —") : QStringLiteral("crushed %1 %").arg(s, 0, 'f', 1));
                dots.push_back(blue);
            }
            QStringList state;
            if (has(cur, AiFill)) state << QStringLiteral("AI fill");
            if (has(cur, Cached)) state << QStringLiteral("cached");
            if (!state.isEmpty()) {
                lines << state.join(QStringLiteral(" · "));
                dots.push_back(has(cur, AiFill) ? violet : ok);
            }
            p.setFont(small);
            const QFontMetricsF fm(small);
            double tw = 0;
            for (const QString& l : lines) tw = std::max(tw, fm.horizontalAdvance(l));
            const double bw = tw + 26, lh = 14, bh = lines.size() * lh + 8;
            double bx = std::max(x + 10, 40.0);
            if (bx + bw > W - 4) bx = x - 10 - bw;   // keep it inside: the playhead's left near the end
            const QRectF tag(bx, graph->y + 22, bw, bh);
            p.setPen(QPen(line, 1));
            p.setBrush(tok("card"));
            p.drawRoundedRect(tag, 6, 6);
            for (int i = 0; i < lines.size(); ++i) {
                const double ty = tag.top() + 4 + i * lh;
                if (dots[std::size_t(i)].isValid()) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(dots[std::size_t(i)]);
                    p.drawEllipse(QPointF(tag.left() + 10, ty + lh / 2), 3, 3);
                }
                p.setPen(i == 0 ? ink3 : tok("ink"));
                p.setFont(i == 0 ? mono : small);
                p.drawText(QRectF(tag.left() + (i == 0 ? 8 : 18), ty, bw - 20, lh), Qt::AlignVCenter | Qt::AlignLeft, lines[i]);
            }
        }
    }
}

void ScrubBar::mousePressEvent(QMouseEvent* e) {
    setFocus(Qt::MouseFocusReason);
    if (e->button() != Qt::LeftButton) return;
    const QPointF pt = e->position();
    drag_ = 0;
    if (count_ > 1) {
        // an in or out edge: drag it
        if (in_ >= 0 && std::fabs(pt.x() - x_of(in_ - 0.5)) <= kHandle) drag_ = 1;
        else if (out_ >= 0 && std::fabs(pt.x() - x_of(out_ + 0.5)) <= kHandle) drag_ = 2;
        if (drag_) return;
        const int m = marker_at(pt);
        if (m >= 0) {
            selected_marker_ = m;
            if (seek) seek(double(markers_[std::size_t(m)].frame) / (count_ - 1));
            update();
            return;
        }
    }
    if (seek && width() > 0) seek(count_ > 1 ? double(frame_at(pt.x())) / (count_ - 1) : 0.0);
}

void ScrubBar::mouseMoveEvent(QMouseEvent* e) {
    const QPointF pt = e->position();
    if (e->buttons() & Qt::LeftButton) {
        if (drag_ == 1 || drag_ == 2) {
            const int f = frame_at(pt.x() + (drag_ == 1 ? 0.5 * (width() - 1) / std::max(1.0, vb_ - va_) : -0.5 * (width() - 1) / std::max(1.0, vb_ - va_)));
            if (drag_ == 1) in_ = std::min(f, out_ >= 0 ? out_ : count_ - 1);
            else out_ = std::max(f, in_ >= 0 ? in_ : 0);
            update();
            return;
        }
        if (seek && width() > 0) seek(count_ > 1 ? double(frame_at(pt.x())) / (count_ - 1) : 0.0);
        return;
    }
    // Hover: the frame under the pointer, and the cursor over an in/out edge.
    const int was = hover_;
    hover_ = count_ > 1 ? frame_at(pt.x()) : -1;
    const bool on_edge = count_ > 1 && ((in_ >= 0 && std::fabs(pt.x() - x_of(in_ - 0.5)) <= kHandle) ||
                                        (out_ >= 0 && std::fabs(pt.x() - x_of(out_ + 0.5)) <= kHandle));
    setCursor(on_edge ? Qt::SizeHorCursor : Qt::PointingHandCursor);
    if (hover_ != was) update();
    // 1.3.2 (user feedback): which frame a click here shows, even while the shot plays. 1.5: with what it is.
    if (count_ > 1) {
        QStringList what;
        const int f = hover_;
        if (!std::isnan(clipped_at(f))) what << QStringLiteral("clipped %1 %").arg(clipped_at(f), 0, 'f', 1);
        if (!std::isnan(crushed_at(f))) what << QStringLiteral("crushed %1 %").arg(crushed_at(f), 0, 'f', 1);
        if (has(f, AiFill)) what << QStringLiteral("AI fill");
        if (has(f, Cached)) what << QStringLiteral("cached in RAM");
        else if (has(f, DiskCached)) what << QStringLiteral("cached on disk");
        QString tip = QStringLiteral("Frame %1 of %2 · %3").arg(f + 1).arg(count_).arg(timecode(f, fps_));
        if (!what.isEmpty()) tip += QStringLiteral("\n") + what.join(QStringLiteral(" · "));
        const int m = marker_at(pt);
        if (m >= 0) {
            const Marker& mk = markers_[std::size_t(m)];
            tip = QStringLiteral("Marker at %1\n%2\nDouble-click to edit · right-click for colour or remove")
                      .arg(timecode(mk.frame, fps_), mk.note.isEmpty() ? QStringLiteral("(no note)") : mk.note);
        } else if (on_edge) {
            tip += QStringLiteral("\nDrag to move the %1 point").arg(in_ >= 0 && std::fabs(pt.x() - x_of(in_ - 0.5)) <= kHandle ? "in" : "out");
        } else {
            tip += QStringLiteral("\nClick to see it, drag to scrub");
        }
        QToolTip::showText(e->globalPosition().toPoint(), tip, this);
    }
}

void ScrubBar::mouseReleaseEvent(QMouseEvent* e) {
    QWidget::mouseReleaseEvent(e);
    if ((drag_ == 1 || drag_ == 2) && in_out_dragged) in_out_dragged(in_, out_);
    drag_ = 0;
    if (released) released();
}

void ScrubBar::mouseDoubleClickEvent(QMouseEvent* e) {
    const int m = marker_at(e->position());
    if (m >= 0 && edit_marker) {
        edit_marker(m);
        return;
    }
    QWidget::mouseDoubleClickEvent(e);
}

void ScrubBar::wheelEvent(QWheelEvent* e) {
    if (count_ <= 1) return;
    const double steps = e->angleDelta().y() / 120.0;
    if (e->modifiers() & (Qt::ControlModifier | Qt::AltModifier)) {   // zoom around the pointer
        zoom_by(std::pow(1.25, steps), va_ + std::clamp(e->position().x() / std::max(1.0, double(width() - 1)), 0.0, 1.0) * (vb_ - va_));
        e->accept();
        return;
    }
    if (zoomed()) {   // pan
        const double d = (e->angleDelta().x() != 0 ? -e->angleDelta().x() : -e->angleDelta().y()) / 120.0 * (vb_ - va_) * 0.15;
        va_ += d;
        vb_ += d;
        clamp_view();
        update();
        if (view_changed) view_changed();
        e->accept();
        return;
    }
    QWidget::wheelEvent(e);
}

void ScrubBar::leaveEvent(QEvent* e) {
    hover_ = -1;
    update();
    QWidget::leaveEvent(e);
}

void ScrubBar::contextMenuEvent(QContextMenuEvent* e) {
    if (count_ <= 0) return;
    QMenu menu(this);
    const int m = marker_at(e->pos());
    if (m >= 0) {
        const int idx = m;
        menu.addAction(QStringLiteral("Edit note…"), this, [this, idx] { if (edit_marker) edit_marker(idx); });
        QMenu* col = menu.addMenu(QStringLiteral("Colour"));
        for (const auto& [name, c] : marker_colours()) {
            QPixmap dot(12, 12);
            dot.fill(Qt::transparent);
            QPainter dp(&dot);
            dp.setRenderHint(QPainter::Antialiasing);
            dp.setPen(Qt::NoPen);
            dp.setBrush(c);
            dp.drawEllipse(1, 1, 10, 10);
            dp.end();
            const QColor cc = c;
            col->addAction(QIcon(dot), name, this, [this, idx, cc] { if (recolour_marker) recolour_marker(idx, cc); });
        }
        menu.addAction(QStringLiteral("Remove marker"), this, [this, idx] { if (remove_marker) remove_marker(idx); });
    } else {
        const int f = frame_at(e->pos().x());
        menu.addAction(QStringLiteral("Mark in here  (I)"), this, [this, f] { if (mark_in) mark_in(f); });
        menu.addAction(QStringLiteral("Mark out here  (O)"), this, [this, f] { if (mark_out) mark_out(f); });
        QAction* clr = menu.addAction(QStringLiteral("Clear in and out"), this, [this] { if (clear_in_out) clear_in_out(); });
        clr->setEnabled(in_ >= 0 || out_ >= 0);
        menu.addSeparator();
        menu.addAction(QStringLiteral("Add marker here  (M)"), this, [this, f] { if (add_marker) add_marker(f); });
        menu.addSeparator();
        QAction* z = menu.addAction(QStringLiteral("Zoom to in and out"), this, [this] {
            const int a = std::max(0, in_), b = out_ >= 0 ? out_ : count_ - 1;
            va_ = a - 2;
            vb_ = b + 2;
            clamp_view();
            update();
            if (view_changed) view_changed();
        });
        z->setEnabled(in_ >= 0 || out_ >= 0);
        menu.addAction(QStringLiteral("Fit the shot  (Shift+Z)"), this, [this] { fit(); });
    }
    menu.exec(e->globalPos());
}

bool ScrubBar::event(QEvent* e) {
    // The timeline's keys win over the window's single-key shortcuts (O opens, M masters) while it has focus.
    if (e->type() == QEvent::ShortcutOverride) {
        auto* k = static_cast<QKeyEvent*>(e);
        const int key = k->key();
        const bool plain = !(k->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
        if (plain && (key == Qt::Key_I || key == Qt::Key_O || key == Qt::Key_M || key == Qt::Key_J || key == Qt::Key_K ||
                      key == Qt::Key_L || key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down ||
                      key == Qt::Key_Home || key == Qt::Key_End || key == Qt::Key_Plus || key == Qt::Key_Equal ||
                      key == Qt::Key_Minus || key == Qt::Key_Z)) {
            e->accept();
            return true;
        }
    }
    return QWidget::event(e);
}

void ScrubBar::keyPressEvent(QKeyEvent* e) {
    const bool plain = !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
    if (plain && (e->key() == Qt::Key_Plus || e->key() == Qt::Key_Equal)) return zoom_by(1.5);
    if (plain && e->key() == Qt::Key_Minus) return zoom_by(1.0 / 1.5);
    if (e->key() == Qt::Key_Z && (e->modifiers() & Qt::ShiftModifier)) return fit();
    if (key_pressed && key_pressed(e)) return;
    QWidget::keyPressEvent(e);
}

// ---- ShuttleMeter ---------------------------------------------------------------------------------------------

ShuttleMeter::ShuttleMeter(QWidget* parent) : QWidget(parent) {
    setObjectName("timelineShuttle");
    setFixedSize(124, 28);
    setToolTip(QStringLiteral("Shuttle: L plays forward (again: 2\u00d7, 4\u00d7), J backward (again: faster), K stops"));
}

void ShuttleMeter::set_speed(int speed, bool playing) {
    if (speed == speed_ && playing == playing_) return;
    speed_ = std::clamp(speed, -4, 4);
    playing_ = playing;
    update();
}

void ShuttleMeter::paintEvent(QPaintEvent*) {
    // J K L as keys, the one in use lit, and the speed: a chip as the mockup's
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF box(0.5, 0.5, width() - 1, height() - 1);
    p.setPen(QPen(tok("raise"), 1));
    p.setBrush(tok("bg"));
    p.drawRoundedRect(box, 8, 8);
    QFont mono(QStringLiteral("Geist Mono"));
    mono.setPixelSize(11);
    p.setFont(mono);
    const int s = speed_ == 0 && playing_ ? 1 : speed_;
    const char lit = s < 0 ? 'J' : s > 0 ? 'L' : 'K';
    double x = 8;
    const double kh = 18, ky = (height() - kh) / 2;
    for (char k : {'J', 'K', 'L'}) {
        const QRectF key(x, ky, 20, kh);
        p.setPen(Qt::NoPen);
        p.setBrush(k == lit ? tok("accent") : tok("card"));
        p.drawRoundedRect(key, 4, 4);
        p.setPen(k == lit ? QColor(Qt::white) : tok("ink-2"));
        p.drawText(key, Qt::AlignCenter, QString(QChar(k)));
        x += 24;
    }
    QFont f = font();
    f.setPixelSize(11);
    f.setWeight(QFont::Medium);
    p.setFont(f);
    p.setPen(tok("ink"));
    const QString state = s == 0 ? QStringLiteral("\u25a0") : QStringLiteral("%1 %2\u00d7").arg(s > 0 ? QStringLiteral("\u25b6") : QStringLiteral("\u25c0")).arg(std::abs(s));
    p.drawText(QRectF(x + 2, 0, width() - x - 6, height()), Qt::AlignVCenter | Qt::AlignLeft, state);
}

}  // namespace rudra::app
