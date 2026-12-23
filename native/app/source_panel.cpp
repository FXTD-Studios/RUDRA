#include "source_panel.hpp"

#include <QComboBox>
#include <QDoubleValidator>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSettings>
#include <QIcon>
#include <QImage>
#include <QPixmap>
#include <QScrollArea>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "rudra/core/baseline.hpp"
#include "theme.hpp"
#include "widgets.hpp"

namespace rudra::app {

QLabel* health_icon(const QString& kind, QWidget* parent) {
    // 15 Dec 2026: the approved line icons (24 px grid, 1.5 px stroke, one colour; RUDRA redesign canvas).
    // Compression: a ramp broken into steps, what blocking does to a dark gradient.
    // Dead pixels: a 3 x 3 patch of sensor sites with the middle one crossed out.
    const bool dead = kind == QLatin1String("dead");
    const QColor ink = theme_colour(QStringLiteral("ink-2"));
    const QColor edge = theme_colour(QStringLiteral("line-2"));
    const qreal dpr = 2.0;
    QPixmap pm(QSize(28, 28) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    {
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(edge, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(0.5, 0.5, 27, 27), 2, 2);
        p.translate(5, 5);
        p.scale(0.75, 0.75);   // the 24 px grid in an 18 px square
        QPen pen(ink, 1.5 / 0.75 * 0.85);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        p.setPen(pen);
        if (dead) {
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) {
                    const QRectF cell(3 + c * 6.75, 3 + r * 6.75, 4.5, 4.5);
                    if (r == 1 && c == 1) {
                        p.drawLine(cell.topLeft() + QPointF(0.5, 0.5), cell.bottomRight() - QPointF(0.5, 0.5));
                        p.drawLine(cell.topRight() + QPointF(-0.5, 0.5), cell.bottomLeft() + QPointF(0.5, -0.5));
                    } else {
                        p.drawRoundedRect(cell, 1, 1);
                    }
                }
        } else {
            p.drawRoundedRect(QRectF(3, 3, 18, 18), 3, 3);
            QPainterPath steps;
            steps.moveTo(3, 16);
            steps.lineTo(9, 16);
            steps.lineTo(9, 12);
            steps.lineTo(15, 12);
            steps.lineTo(15, 8);
            steps.lineTo(21, 8);
            p.drawPath(steps);
            p.setOpacity(0.45);
            p.drawLine(QPointF(9, 16), QPointF(9, 21));
            p.drawLine(QPointF(15, 12), QPointF(15, 21));
        }
    }
    auto* l = new QLabel(parent);
    l->setObjectName(dead ? QStringLiteral("healthIconDead") : QStringLiteral("healthIconCompression"));
    l->setPixmap(pm);
    l->setFixedSize(28, 28);
    l->setProperty("role", "health-icon");
    return l;
}

namespace {

QString nits_text(double n) {
    if (n >= 100.0) return QString::number(std::llround(n)) + " nits";
    if (n >= 10.0) return QString::number(n, 'f', 1) + " nits";
    return QString::number(n, 'f', 2) + " nits";
}

QString stops_text(double a, double b) {
    const double s = std::log2(a / b);
    return (s >= 0 ? "+" : "") + QString::number(s, 'f', 2);
}

QLabel* readout_row(QVBoxLayout* v, const QString& key, QLabel*& value, QWidget* parent) {
    auto* w = new QWidget(parent);
    w->setProperty("role", "prow");
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 3, 0, 3);
    h->setSpacing(6);
    auto* k = new QLabel(key, w);
    k->setProperty("role", "key");
    k->setProperty("nowrap", true);   // 6 Dec 2026: a key is one line; the value takes what is left
    h->addWidget(k);
    h->addStretch(1);
    value = new QLabel(w);
    value->setProperty("role", "value");
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    h->addWidget(value);
    v->addWidget(w);
    return value;
}

}  // namespace

SourceCurvePlot::SourceCurvePlot(QWidget* parent) : QWidget(parent) {
    setObjectName("sourcePlot");
    setMinimumHeight(140);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void SourceCurvePlot::set_source(SourceCurve source, float corpus_ev) {
    source_ = source;
    corpus_ev_ = corpus_ev;
    update();
}

void SourceCurvePlot::set_calibration(std::vector<CalibrationPoint> points) {
    calibration_ = std::move(points);
    update();
}

void SourceCurvePlot::set_reference(ReferenceFit fit) {
    reference_ = std::move(fit);
    update();
}

void SourceCurvePlot::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = rect();
    p.setPen(QPen(theme_colour("line-2"), 1.0));
    p.setBrush(theme_colour("scope-bg"));
    p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 6.0, 6.0);

    const double L = 46.0, R = 10.0, T = 10.0, B = 24.0;
    const double ymin = std::log2(0.05), ymax = std::log2(4000.0);
    auto X = [&](double code) { return L + (r.width() - L - R) * code / 255.0; };
    auto Y = [&](double nits) {
        const double t = (std::log2(std::max(nits, 0.05)) - ymin) / (ymax - ymin);
        return T + (r.height() - T - B) * (1.0 - std::clamp(t, 0.0, 1.0));
    };
    QFont f = font();
    f.setPointSizeF(std::max(7.0, f.pointSizeF() - 2.0));
    p.setFont(f);
    p.setPen(QPen(theme_colour("scope-line"), 1.0));
    const QColor ink4 = theme_colour("ink-4");
    for (double n : {0.1, 1.0, 10.0, 100.0, 1000.0}) {
        const double y = Y(n);
        p.setPen(QPen(theme_colour("scope-line"), 1.0));
        p.drawLine(QPointF(L, y), QPointF(r.width() - R, y));
        p.setPen(ink4);
        p.drawText(QRectF(0, y - 7, L - 5, 14), Qt::AlignRight | Qt::AlignVCenter,
                   n >= 1.0 ? QString::number(int(n)) : QString::number(n, 'f', 1));
    }
    for (int c : {0, 64, 128, 192, 255}) {
        const double x = X(c);
        p.setPen(QPen(theme_colour("scope-line"), 1.0));
        p.drawLine(QPointF(x, T), QPointF(x, r.height() - B));
        p.setPen(ink4);
        p.drawText(QRectF(x - 16, r.height() - B + 2, 32, 14), Qt::AlignHCenter | Qt::AlignTop, QString::number(c));
    }
    QColor gold = theme_colour("gold");
    gold.setAlphaF(0.55f);
    p.setPen(QPen(gold, 1.0, Qt::DashLine));
    for (int c : {235, 255}) p.drawLine(QPointF(X(c), T), QPointF(X(c), r.height() - B));

    auto curve = [&](SourceCurve s, const QColor& colour, double width) {
        QPainterPath path;
        for (int c = 1; c <= 255; ++c) {
            const QPointF pt(X(c), Y(source_code_nits(s, c, corpus_ev_)));
            c == 1 ? path.moveTo(pt) : path.lineTo(pt);
        }
        p.setPen(QPen(colour, width));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    };
    curve(SourceCurve::Aces, theme_colour("ink-4"), 1.25);
    curve(source_, theme_colour("accent"), 2.0);
    // The reference's target (3.4) over it, a dot per code the fit saw.
    if (!reference_.empty()) {
        const QColor violet = theme_colour("violet");
        QColor dot = violet;
        dot.setAlphaF(0.45f);
        p.setPen(Qt::NoPen);
        p.setBrush(dot);
        for (int c = 0; c < kSourceCurveKnots; ++c)
            if (c < int(reference_.samples_per_code.size()) && reference_.samples_per_code[std::size_t(c)] > 0)
                p.drawEllipse(QPointF(X(c), Y(std::exp2(double(reference_.target_log2_nits[std::size_t(c)])))), 1.6, 1.6);
        QPainterPath path;
        for (int c = 1; c <= 255; ++c) {
            const QPointF pt(X(c), Y(std::exp2(double(reference_.target_log2_nits[std::size_t(c)]))));
            c == 1 ? path.moveTo(pt) : path.lineTo(pt);
        }
        p.setPen(QPen(violet, 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }
    // The calibrated curve (3.2) over it, when the anchors describe one.
    else if (!calibration_.empty() && calibration_is_monotone(calibration_, source_, corpus_ev_)) {
        const auto params = calibration_params(calibration_, source_, corpus_ev_);
        if (!params.empty()) {
            QPainterPath path;
            for (int c = 1; c <= 255; ++c) {
                const double n = source_code_nits(source_, c, corpus_ev_) * std::exp2(double(params[1 + c]));
                const QPointF pt(X(c), Y(n));
                c == 1 ? path.moveTo(pt) : path.lineTo(pt);
            }
            const QColor ok = theme_colour("ok");
            p.setPen(QPen(ok, 2.0));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
            p.setPen(Qt::NoPen);
            p.setBrush(ok);
            for (const auto& a : calibration_)
                if (a.nits > 0.0) p.drawEllipse(QPointF(X(a.code), Y(a.nits)), 3.5, 3.5);
        }
    }
}

void SourcePanel::set_exr_input(bool shown, ExrInput current) {
    if (!exr_row_) return;
    exr_row_->setVisible(shown);
    const int i = exr_combo_->findData(QString::fromUtf8(exr_input_id(current).data(), int(exr_input_id(current).size())));
    if (i >= 0 && i != exr_combo_->currentIndex()) {
        const bool was = syncing_;
        syncing_ = true;
        exr_combo_->setCurrentIndex(i);
        syncing_ = was;
    }
}

namespace {
// 1.5 row 72 (9 Dec 2026; configs/experiments/row72_auto_source_softroll_1_5.json, gate passed): where the tags can only
// say video, how the shot's highlights end (core/highlight_end.hpp, up to 12 frames spread over it) chooses between the
// shoulder and Reinhard. Before they are read, the tags' suggestion stands.
std::pair<SourceCurve, QString> with_highlights(const SourceCurveSuggestion& sug, const std::optional<HighlightEnd>& hl) {
    QString why = QString::fromStdString(sug.reason);
    if (sug.hdr || sug.curve != kSuggestedVideoCurve || !hl || hl->frames <= 0) return {sug.curve, why};
    const PictureSource ps = source_from_highlights(*hl);
    why += QStringLiteral(" From the picture (%1 frame%2): %3.")
               .arg(hl->frames)
               .arg(hl->frames == 1 ? QString() : QStringLiteral("s"), QString::fromStdString(ps.reason));
    return {ps.curve, why};
}
}  // namespace

void SourcePanel::inspect_source(bool loaded, bool movie, const std::optional<VideoStreamInfo>& stream,
                                 const std::optional<StillColour>& still, const std::optional<SourceWhiteProbe>& whites,
                                 const std::optional<HighlightEnd>& highlights) {
    if (compression_) compression_->setVisible(loaded);
    QString text = "Open a source to inspect its color information.";
    if (loaded && !movie) {
        text = "Still / frame sequence: color profile not available for this frame yet.";
        if (still) {
            text = "Still / frame sequence: " + QString::fromStdString(still->note());
            text += "\nProfile primaries and orientation are inspected; this does not identify the original tone mapper.";
            // 1.5 Step 5 (28 Nov 2026): what the tags point to, and why. Only once the frame's colour has been read
            // (PR #112 review): before that, "no colour tag" would be a guess.
            const auto sug = suggest_source_curve(false, {}, still->tag, still->profile, still->cicp_transfer);
            if (sug.hdr) {   // a PQ or HLG still (cICP): no SDR curve to suggest, as for a movie (PR #109 review)
                text += QStringLiteral("\n%1").arg(QString::fromStdString(sug.reason));
            } else {
                const auto [curve, why] = with_highlights(sug, highlights);
                const auto lab = source_curve_label(curve);
                text += QStringLiteral("\nSuggested Source: %1. %2").arg(QString::fromUtf8(lab.data(), int(lab.size())), why);
            }
        }
    }
    if (loaded && movie) {
        text = "Movie color tags unavailable. Verify the source before delivery.";
        if (stream) {
            auto tag = [](const std::optional<std::string>& value) {
                return value && !value->empty() ? QString::fromStdString(*value) : QStringLiteral("not reported");
            };
            text = QStringLiteral("Reported source: %1 x %2 | %3\nPrimaries: %4 | Transfer: %5\nMatrix: %6 | Range: %7")
                .arg(stream->width).arg(stream->height).arg(QString::fromStdString(stream->pix_fmt))
                .arg(tag(stream->color_primaries), tag(stream->color_transfer), tag(stream->color_space), tag(stream->color_range));
            if (stream->color_range == "tv") {
                // 1.3 (23 Nov 2026): measured on the movie's own codes (probe_source_whites), not only warned.
                if (whites && whites->measured && whites->present())
                    text += QStringLiteral("\nLimited range, with detail above white: %1 % of the pixels on %2 sampled frames "
                                           "(up to code %3; white is %4). It is clipped at decode and Fill clipped highlights "
                                           "rebuilds it; Reconstruct \u203a Keep super-whites keeps it instead.")
                                .arg(100.0 * whites->above_share(), 0, 'f', whites->above_share() < 1e-3 ? 3 : 2)
                                .arg(whites->frames).arg(whites->max_code).arg(whites->white_code);
                else if (whites && whites->measured)
                    text += QStringLiteral("\nLimited range: no detail above white on %1 sampled frames, so nothing is lost at decode.")
                                .arg(whites->frames);
                else
                    text += "\nLimited range: detail above nominal white is currently clipped during decoding. This warning does not mean such detail was detected.";
            }
            if (stream->color_transfer == "smpte2084" || stream->color_transfer == "arib-std-b67")
                text += "\nHDR source detected. This SDR reconstruction workflow is not an HDR passthrough; use an SDR source.";
            text += "\nTags do not identify the original tone mapper. Choose the reconstruction curve below.";
            // 1.5 Step 5 (28 Nov 2026): what the tags point to, and why.
            const auto sug = suggest_source_curve(true, stream->color_transfer.value_or(std::string()));
            if (!sug.hdr) {
                const auto [curve, why] = with_highlights(sug, highlights);
                const auto lab = source_curve_label(curve);
                text += QStringLiteral("\nSuggested Source: %1. %2").arg(QString::fromUtf8(lab.data(), int(lab.size())), why);
            }
        }
    }
    if (inspection_->text() != text) static_cast<NoteLabel*>(inspection_)->setText(text);

    // 1.5: the same, short. Rows of what the file says, one line for what to watch, the suggested curve.
    std::vector<std::pair<QString, QString>> rows;
    QString flag, suggestion, why;
    bool bad = false;
    if (loaded && movie && stream) {
        // 6 Dec 2026: "unknown" / "unspecified" count as no tag; compared as QStrings (QLatin1String("—") was three
        // Latin-1 characters, never the em dash, so an untagged file read "— · —" instead of "Not tagged").
        const QString none = QStringLiteral("\u2014");
        auto tag = [&none](const std::optional<std::string>& value) {
            if (!value || value->empty() || *value == "unknown" || *value == "unspecified" || *value == "reserved") return none;
            return QString::fromStdString(*value);
        };
        // 1.5 final (second design audit): three rows a colourist reads at a glance; the pixel format, the matrix
        // and every tag are in Details.
        auto colour = [&]() -> QString {
            const QString p = tag(stream->color_primaries), t = tag(stream->color_transfer);
            if (p == QLatin1String("bt709") && (t == QLatin1String("bt709") || t == none)) return QStringLiteral("Rec.709");
            if (p == none && t == QLatin1String("bt709")) return QStringLiteral("Rec.709 (transfer only)");
            if (p == none && t == none) return QStringLiteral("Not tagged");
            if (t == QLatin1String("smpte2084")) return QStringLiteral("PQ (HDR)");
            if (t == QLatin1String("arib-std-b67")) return QStringLiteral("HLG (HDR)");
            return QStringLiteral("%1 · %2").arg(p, t);
        };
        const QString range = stream->color_range == "tv"   ? QStringLiteral("Limited (TV)")
                              : stream->color_range == "pc" ? QStringLiteral("Full (PC)")
                                                            : QStringLiteral("Not tagged");
        rows = {{QStringLiteral("Size"), QStringLiteral("%1 × %2").arg(stream->width).arg(stream->height)},
                {QStringLiteral("Colour"), colour()},
                {QStringLiteral("Range"), range}};
        if (stream->color_transfer == "smpte2084" || stream->color_transfer == "arib-std-b67") {
            flag = QStringLiteral("HDR source: RUDRA reconstructs SDR. Use an SDR source.");
            bad = true;
        } else if (stream->color_range == "tv") {
            if (whites && whites->measured && whites->present())
                flag = QStringLiteral("Limited range, with detail above white (%1 %): clipped at decode unless Keep super-whites is on.")
                           .arg(100.0 * whites->above_share(), 0, 'f', whites->above_share() < 1e-3 ? 3 : 2);
            else if (whites && whites->measured)
                flag = QStringLiteral("Limited range: nothing above white, nothing lost at decode.");
            else
                flag = QStringLiteral("Limited range: anything above white is clipped at decode.");
        }
        const auto sug = suggest_source_curve(true, stream->color_transfer.value_or(std::string()));
        if (!sug.hdr) {
            const auto [curve, reason] = with_highlights(sug, highlights);
            const auto lab = source_curve_label(curve);
            suggestion = QString::fromUtf8(lab.data(), int(lab.size()));
            why = reason;
            suggested_ = curve;
        }
    } else if (loaded && !movie && still) {
        rows = {{QStringLiteral("Kind"), QStringLiteral("Still / frame sequence")},
                {QStringLiteral("Colour"), QString::fromStdString(still->note())}};
        const auto sug = suggest_source_curve(false, {}, still->tag, still->profile, still->cicp_transfer);
        if (sug.hdr) {
            flag = QString::fromStdString(sug.reason);
            bad = true;
        } else {
            const auto [curve, reason] = with_highlights(sug, highlights);
            const auto lab = source_curve_label(curve);
            suggestion = QString::fromUtf8(lab.data(), int(lab.size()));
            why = reason;
            suggested_ = curve;
        }
    }
    if (suggestion.isEmpty()) suggested_.reset();
    set_summary(rows, flag, bad, suggestion, why);
}

void SourcePanel::set_summary(const std::vector<std::pair<QString, QString>>& rows, const QString& flag, bool flag_bad,
                              const QString& suggestion, const QString& why) {
    const bool any = !rows.empty();
    summary_->setVisible(any);
    // No shot, or the colour not read yet: the report is one short line, shown whole.
    inspection_->setVisible(!any || details_open_);
    details_btn_->setText(details_open_ ? QStringLiteral("File report ▾") : QStringLiteral("File report ▸"));
    auto* rv = static_cast<QVBoxLayout*>(summary_rows_->layout());
    while (QLayoutItem* it = rv->takeAt(0)) {
        if (it->widget()) it->widget()->deleteLater();
        delete it;
    }
    for (const auto& [k, val] : rows) {
        QLabel* value = nullptr;
        readout_row(rv, k, value, summary_rows_);
        value->setText(val);
        value->setToolTip(val);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        // A long profile note wraps on its own line rather than pushing the key off.
        if (val.size() > 34) {
            value->setWordWrap(true);
            value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            value->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        }
    }
    static_cast<NoteLabel*>(flag_)->setText(flag);
    flag_->setVisible(!flag.isEmpty());
    flag_->setProperty("state", flag_bad ? "bad" : "warn");
    flag_->style()->unpolish(flag_);
    flag_->style()->polish(flag_);
    suggest_->setText(suggestion.isEmpty() ? QString() : QStringLiteral("Suggested: %1").arg(suggestion));
    suggest_->setToolTip(why);
    sync_suggestion();
}

// 6 Dec 2026 (Ahmed: a better Source card): the suggestion sits under the Curve menu it is about, with Use when the
// curve on screen is another one, and a quiet tick when it is the suggested one.
void SourcePanel::sync_suggestion() {
    if (!suggest_row_) return;
    const bool any = suggested_.has_value() && summary_ && !summary_->isHidden();
    suggest_row_->setVisible(any);
    suggest_->setVisible(any);
    if (!any) return;
    const bool using_it = *suggested_ == source_;
    suggest_use_->setVisible(!using_it);
    suggest_->setProperty("state", using_it ? "on" : "");
    suggest_->style()->unpolish(suggest_);
    suggest_->style()->polish(suggest_);
    suggest_ok_->setVisible(using_it);
}

SourcePanel::SourcePanel(QWidget* parent) : QWidget(parent) {
    setObjectName("sourcePanel");
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(12);
    // 6 Dec 2026: never smaller than what it holds (the readouts were drawn over the graph on Windows: the pinned
    // column gave the panel less than its rows need).
    if (!qEnvironmentVariableIsSet("RUDRA_NO_CARD_MIN")) v->setSizeConstraint(QLayout::SetMinimumSize);
    // 14 Nov 2026: a NoteLabel, whose height is its text's at the column's width; a plain QLabel came up
    // a line short in the pinned column and its last line was drawn under the curve buttons.
    summary_ = new QWidget(this);
    summary_->setObjectName("sourceSummary");
    {
        auto* sv = new QVBoxLayout(summary_);
        sv->setContentsMargins(0, 0, 0, 0);
        sv->setSpacing(8);
        summary_rows_ = new QWidget(summary_);
        summary_rows_->setObjectName("sourceSummaryRows");
        auto* rv = new QVBoxLayout(summary_rows_);
        rv->setContentsMargins(0, 0, 0, 0);
        rv->setSpacing(0);
        sv->addWidget(summary_rows_);
        flag_ = new NoteLabel({}, "sourceFlag", "note", summary_);
        flag_->setTextFormat(Qt::PlainText);
        sv->addWidget(flag_);
        auto* sh = new QHBoxLayout;
        sh->setContentsMargins(0, 0, 0, 0);
        sh->setSpacing(8);
        suggest_ = new QLabel(this);   // placed under the Curve menu below
        suggest_->setObjectName("sourceSuggest");
        suggest_->setProperty("role", "source-suggest");
        suggest_->setTextFormat(Qt::PlainText);
        suggest_->setWordWrap(true);
        suggest_->setMinimumWidth(0);
        suggest_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
        sh->addStretch(1);
        details_btn_ = new QPushButton(QStringLiteral("File report ▸"), summary_);
        details_btn_->setObjectName("sourceDetailsBtn");
        details_btn_->setProperty("role", "link");
        details_btn_->setFlat(true);
        details_btn_->setCursor(Qt::PointingHandCursor);
        details_btn_->setFocusPolicy(Qt::NoFocus);
        details_btn_->setToolTip(QStringLiteral("The whole report: every tag the file carries, and why the curve is suggested"));
        sh->addWidget(details_btn_);
        sv->addLayout(sh);
    }
    v->addWidget(summary_);
    details_open_ = QSettings().value(QStringLiteral("ui/sourceDetails"), false).toBool();
    inspection_ = new NoteLabel({}, "sourceInspection", {}, this);
    inspection_->setTextFormat(Qt::PlainText);
    inspection_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(inspection_);
    connect(details_btn_, &QPushButton::clicked, this, [this] {
        details_open_ = !details_open_;
        QSettings().setValue(QStringLiteral("ui/sourceDetails"), details_open_);
        inspection_->setVisible(details_open_);
        details_btn_->setText(details_open_ ? QStringLiteral("File report ▾") : QStringLiteral("File report ▸"));
    });
    inspect_source(false, false, {});
    // 1.3 (24 Nov 2026, Ahmed): JPEG / MP4 block artifacts, checked (and cleaned when there are any) from here,
    // under what the source reports; the line beside the button says what was found.
    compression_ = new QWidget(this);
    compression_->setObjectName("sourceCompression");
    // 1.5 (4 Dec 2026): the button and the Shadow clean on one row, what was found under them at the panel's width.
    auto* cmv = new QVBoxLayout(compression_);
    cmv->setContentsMargins(0, 0, 0, 0);
    cmv->setSpacing(6);
    auto* ch = new QHBoxLayout;
    ch->setContentsMargins(0, 0, 0, 0);
    ch->setSpacing(8);
    cmv->addLayout(ch);
    compression_btn_ = new QPushButton(QStringLiteral("Check compression"), compression_);
    compression_btn_->setObjectName("sourceCheckCompression");
    compression_btn_->setToolTip(QStringLiteral("Measures JPEG and MP4 block artifacts on 5 frames of the shot. When there are any, "
                                                "RUDRA cleans them into a lossless copy at the gentlest strength that removes them "
                                                "and uses that copy as the shot; the original file is not touched"));
    connect(compression_btn_, &QPushButton::clicked, this, [this] {
        if (compression_stoppable_) {
            if (stop_compression) stop_compression();
            return;
        }
        if (check_compression) check_compression();
    });
    compression_line_ = new NoteLabel({}, "sourceCompressionStatus", {}, compression_);
    compression_line_->setTextFormat(Qt::PlainText);
    // 1.5 final (design audit): in the Picture health card, a row like the dead pixel fixer's: what it is on the left,
    // its action on the right, what was found under it, then the Shadows strength.
    {
        auto* tcol = new QVBoxLayout;
        tcol->setSpacing(2);
        auto* tl = new QLabel(QStringLiteral("Compression"), compression_);
        tl->setObjectName("healthCompressionTitle");
        tl->setProperty("role", "key");
        tcol->addWidget(tl);
        auto* sub = new QLabel(QStringLiteral("The codec's blocks in the shadows"), compression_);
        sub->setProperty("role", "note");
        sub->setWordWrap(true);
        tcol->addWidget(sub);
        ch->addWidget(health_icon(QStringLiteral("compression"), compression_), 0, Qt::AlignVCenter);
        ch->addLayout(tcol, 1);
        sub->setObjectName("healthCompressionLine");
        sub->setText(QStringLiteral("Blocks in the shadows"));
    }
    // 1.5 final (second audit): the row's action is a word, as a Settings row's: Check. The strength is the check's
    // own (Auto, Light, Standard, Strong on the Compression page); the Shadows picker stays, out of sight, for it.
    compression_btn_->setText(QStringLiteral("Check"));
    compression_btn_->setProperty("role", "row-link");
    compression_btn_->setCursor(Qt::PointingHandCursor);
    ch->addWidget(compression_btn_, 0, Qt::AlignVCenter);
    cmv->addWidget(compression_line_);
    compression_line_->hide();
    auto* ch2 = new QHBoxLayout;
    ch2->setContentsMargins(0, 0, 0, 0);
    ch2->setSpacing(8);
    cmv->addLayout(ch2);
    ch = ch2;
    auto* sl = new QLabel(QStringLiteral("Shadows"), compression_);
    sl->setProperty("role", "key");
    sl->setProperty("nowrap", true);
    ch->addWidget(sl);
    shadow_combo_ = new QComboBox(compression_);
    shadow_combo_->setObjectName("sourceShadowClean");
    for (const auto& [id, words] : std::vector<std::pair<QString, QString>>{{QStringLiteral("auto"), QStringLiteral("Auto")},
                                                                           {QStringLiteral("off"), QStringLiteral("Off")},
                                                                           {QStringLiteral("light"), QStringLiteral("Light")},
                                                                           {QStringLiteral("standard"), QStringLiteral("Standard")},
                                                                           {QStringLiteral("strong"), QStringLiteral("Strong")}})
        shadow_combo_->addItem(words, id);
    shadow_combo_->setCurrentIndex(std::max(0, shadow_combo_->findData(QSettings().value(QStringLiteral("clean/shadows"),
                                                                                         QStringLiteral("auto")))));
    shadow_combo_->setToolTip(QStringLiteral(
        "Shadow clean: the compression a raised exposure shows in the darks (blocks, flat patches, banding), cleaned with "
        "a smoothing that only moves each pixel by a code or two, so edges and texture stay. Auto picks the strength from "
        "the file's bitrate, codec and the lifted shadows' block grid. Used the next time the shot is checked"));
    connect(shadow_combo_, &QComboBox::activated, this, [this](int i) {
        QSettings().setValue(QStringLiteral("clean/shadows"), shadow_combo_->itemData(i).toString());
        if (shadow_clean_changed) shadow_clean_changed();
    });
    ch->addWidget(shadow_combo_, 1);
    sl->hide();
    shadow_combo_->hide();
    v->addWidget(compression_);
    compression_->hide();   // with a shot (inspect_source)
    // 29 Nov 2026 (user feedback: "like Nuke"): what an EXR's numbers mean, as a Read's colorspace. RUDRA brings them
    // to linear Rec.709, clips at 1.0 and reads BT.1886 codes; ACES files are converted rather than read as Rec.709.
    exr_row_ = new QWidget(this);
    exr_row_->setObjectName("sourceExrInput");
    auto* eh = new QHBoxLayout(exr_row_);
    eh->setContentsMargins(0, 0, 0, 0);
    eh->setSpacing(10);
    auto* el = new QLabel(QStringLiteral("EXR colourspace"), exr_row_);
    exr_combo_ = new QComboBox(exr_row_);
    exr_combo_->setObjectName("sourceExrInputCombo");
    for (ExrInput e : all_exr_inputs())
        exr_combo_->addItem(QString::fromUtf8(exr_input_label(e).data(), int(exr_input_label(e).size())),
                            QString::fromUtf8(exr_input_id(e).data(), int(exr_input_id(e).size())));
    exr_combo_->setToolTip(QStringLiteral(
        "What the EXR's values are, as a Nuke Read's colorspace. Linear Rec.709: linear light with Rec.709 / sRGB "
        "primaries. ACEScg and ACES2065-1: converted to Rec.709 (Bradford, D60 to D65). sRGB: values that are display "
        "codes already. Values above 1.0 after the conversion are clipped: RUDRA reads SDR."));
    connect(exr_combo_, &QComboBox::activated, this, [this](int i) {
        if (syncing_ || !exr_input_picked) return;
        if (auto e = exr_input_from_id(exr_combo_->itemData(i).toString().toStdString())) exr_input_picked(*e);
    });
    eh->addWidget(el);
    eh->addWidget(exr_combo_, 1);
    v->addWidget(exr_row_);
    exr_row_->hide();   // with EXR frames (set_exr_input)
    std::vector<std::pair<QString, QString>> buttons;
    for (SourceCurve c : all_source_curves())
        buttons.push_back({QString::fromUtf8(source_curve_id(c).data(), int(source_curve_id(c).size())),
                           QString::fromUtf8(source_curve_label(c).data(), int(source_curve_label(c).size()))});
    seg_ = new Seg("source", buttons, this, true, 2);   // 14 Nov 2026: two columns; three cut "BT.1886 shadows"
    for (SourceCurve c : all_source_curves()) {
        if (auto* b = seg_->button(QString::fromUtf8(source_curve_id(c).data(), int(source_curve_id(c).size()))))
            b->setToolTip(QString::fromUtf8(source_curve_detail(c).data(), int(source_curve_detail(c).size())));
    }
    seg_->clicked = [this](const QString& k) {
        if (auto c = parse_source_curve(k.toStdString()); c && picked) picked(*c);
    };
    v->addWidget(seg_);
    // 1.5 final (4 Dec 2026, design audit approved by Ahmed): the ten curve buttons are one menu, "Curve", as a Mac
    // inspector picks one of many; the buttons stay for what reads them, hidden, and the graph is behind the fold below.
    seg_->hide();
    {
        auto* crow = new QWidget(this);
        crow->setObjectName("sourceCurveRow");
        auto* ch = new QHBoxLayout(crow);
        ch->setContentsMargins(0, 0, 0, 0);
        ch->setSpacing(10);
        auto* cl = new QLabel(QStringLiteral("Curve"), crow);
        cl->setProperty("role", "key");
        cl->setProperty("nowrap", true);
        ch->addWidget(cl);
        curve_combo_ = new QComboBox(crow);
        curve_combo_->setObjectName("sourceCurveCombo");
        // The longest choice determines the popup width, not the inspector width.
        curve_combo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        curve_combo_->setMinimumContentsLength(10);
        curve_combo_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        for (SourceCurve c : all_source_curves()) {
            curve_combo_->addItem(QString::fromUtf8(source_curve_label(c).data(), int(source_curve_label(c).size())),
                                  QString::fromUtf8(source_curve_id(c).data(), int(source_curve_id(c).size())));
            curve_combo_->setItemData(curve_combo_->count() - 1,
                                      QString::fromUtf8(source_curve_detail(c).data(), int(source_curve_detail(c).size())),
                                      Qt::ToolTipRole);
        }
        curve_combo_->setToolTip(QStringLiteral("The curve that made the SDR: the baseline is its inverse"));
        connect(curve_combo_, &QComboBox::activated, this, [this](int i) {
            if (auto c = parse_source_curve(curve_combo_->itemData(i).toString().toStdString()); c && picked) picked(*c);
        });
        ch->addWidget(curve_combo_, 1);
        v->addWidget(crow);
        suggest_row_ = new QWidget(this);
        suggest_row_->setObjectName("sourceSuggestRow");
        auto* sgh = new QHBoxLayout(suggest_row_);
        sgh->setContentsMargins(0, 0, 0, 0);
        sgh->setSpacing(8);
        suggest_->setParent(suggest_row_);
        sgh->addWidget(suggest_);
        suggest_ok_ = new QLabel(QStringLiteral("\u2713 in use"), suggest_row_);
        suggest_ok_->setObjectName("sourceSuggestOk");
        suggest_ok_->setProperty("role", "note");
        suggest_ok_->setProperty("nowrap", true);
        sgh->addWidget(suggest_ok_);
        sgh->addStretch(1);
        suggest_use_ = new QPushButton(QStringLiteral("Use"), suggest_row_);
        suggest_use_->setObjectName("sourceSuggestUse");
        suggest_use_->setToolTip(QStringLiteral("Set the curve to the suggested one"));
        suggest_use_->setFixedHeight(26);
        connect(suggest_use_, &QPushButton::clicked, this, [this] {
            if (suggested_ && picked) picked(*suggested_);
        });
        sgh->addWidget(suggest_use_);
        suggest_row_->hide();
        v->addWidget(suggest_row_);
    }
    plot_ = new SourceCurvePlot(this);
    plot_->setFixedHeight(150);
    v->addWidget(plot_);
    auto* rows = new QWidget(this);
    auto* rv = new QVBoxLayout(rows);
    rv->setContentsMargins(0, 0, 0, 0);
    rv->setSpacing(0);
    readout_row(rv, "Middle grey (code 118)", grey_, rows);
    readout_row(rv, "Diffuse white (code 235)", white_, rows);
    readout_row(rv, "Clip (code 255)", clip_, rows);
    readout_row(rv, "vs ACES (grey \u00b7 white)", delta_, rows);   // 6 Dec 2026: short enough for one line
    rows->setObjectName("sourceReadouts");
    v->addWidget(rows);

    // Calibrate (3.2): three anchors, each a pick button, the code it read,
    // the nits it should be, and its delta against the picker's curve.
    // 1.5 final (6 Dec 2026, Ahmed: the rows were still drawn over each other on Windows): every row is a widget of
    // its own, of a fixed height, so no layout can squeeze two rows into one; the hint is one line under the title
    // (it wrapped beside it, and a wrapped QLabel comes up short in the pinned column); the status line is a
    // NoteLabel (its height is its text's at the column's width) and shares its row with Clear.
    auto section = [this](const QString& id, const QString& title, const QString& hint, QVBoxLayout*& out) {
        auto* w = new QWidget(this);
        w->setObjectName(id);
        out = new QVBoxLayout(w);
        out->setContentsMargins(0, 20, 0, 0);
        out->setSpacing(8);
        if (!qEnvironmentVariableIsSet("RUDRA_NO_CARD_MIN")) out->setSizeConstraint(QLayout::SetMinimumSize);   // never smaller than what it holds
        auto* t = new QLabel(title, w);
        t->setObjectName(id + QStringLiteral("Title"));
        t->setProperty("role", "card-head");
        t->setProperty("nowrap", true);
        out->addWidget(t);
        auto* h = new NoteLabel(hint, id + QStringLiteral("Hint"), QStringLiteral("note"), w);
        out->addWidget(h);
        out->addSpacing(2);
        return w;
    };
    auto status_row = [](QWidget* parent, QVBoxLayout* into, NoteLabel*& line, const QString& line_id, QPushButton*& clear,
                         const QString& clear_id) {
        auto* row = new QWidget(parent);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 2, 0, 0);
        h->setSpacing(12);
        line = new NoteLabel({}, line_id, QStringLiteral("note"), row);
        h->addWidget(line, 1, Qt::AlignVCenter);
        clear = new QPushButton(QStringLiteral("Clear"), row);
        clear->setObjectName(clear_id);
        clear->setFixedHeight(28);
        h->addWidget(clear, 0, Qt::AlignVCenter);
        into->addWidget(row);
    };

    QVBoxLayout* cv = nullptr;
    auto* cal = section(QStringLiteral("calibrate"), QStringLiteral("Calibrate"),
                        QStringLiteral("Pick a patch on the frame, type its nits."), cv);
    calibrate_ = cal;
    static const char* kLabels[kMaxCalibrationPoints] = {"Black", "18% grey", "Highlight"};
    auto* anchors = new QWidget(cal);
    anchors->setObjectName("calRows");
    auto* av = new QVBoxLayout(anchors);
    av->setContentsMargins(0, 0, 0, 0);
    av->setSpacing(2);
    cv->addWidget(anchors);
    for (int i = 0; i < kMaxCalibrationPoints; ++i) {
        Row& r = rows_[i];
        auto* row = new QWidget(anchors);
        row->setObjectName(QString("calRow%1").arg(i));
        row->setFixedHeight(32);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(10);
        r.pick = new QPushButton(QString::number(i + 1), row);
        r.pick->setObjectName(QString("calPick%1").arg(i));
        r.pick->setProperty("role", "pick");
        r.pick->setCheckable(true);
        r.pick->setToolTip("Pick on the frame");
        r.pick->setFixedSize(22, 22);
        connect(r.pick, &QPushButton::clicked, this, [this, i] {
            if (arm) arm(armed_ == i ? -1 : i);
        });
        auto* lab = new QLabel(kLabels[i], row);
        lab->setProperty("role", "key");
        r.code = new QLabel("\u2014", row);
        r.code->setObjectName(QString("calCode%1").arg(i));
        r.code->setProperty("role", "value");
        r.code->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        r.code->setToolTip(QStringLiteral("The code the pick read"));
        r.code->setMinimumWidth(34);
        r.nits = new QLineEdit(row);
        r.nits->setObjectName(QString("calNits%1").arg(i));
        r.nits->setPlaceholderText("nits");
        r.nits->setAlignment(Qt::AlignRight);
        r.nits->setFixedSize(88, 28);
        auto* valid = new QDoubleValidator(0.0, 100000.0, 3, r.nits);
        valid->setNotation(QDoubleValidator::StandardNotation);
        r.nits->setValidator(valid);
        connect(r.nits, &QLineEdit::editingFinished, this, [this, i] {
            if (!syncing_) emit_anchor(i, -1);
        });
        r.delta = new QLabel(row);
        r.delta->setObjectName(QString("calDelta%1").arg(i));
        r.delta->setProperty("role", "note");
        r.delta->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        r.delta->setToolTip(QStringLiteral("Against the picker's curve"));
        for (QWidget* w : std::initializer_list<QWidget*>{lab, r.code, r.delta}) w->setProperty("nowrap", true);
        h->addWidget(r.pick, 0, Qt::AlignVCenter);
        h->addWidget(lab, 1, Qt::AlignVCenter);
        h->addWidget(r.code, 0, Qt::AlignVCenter);
        h->addWidget(r.nits, 0, Qt::AlignVCenter);
        h->addWidget(r.delta, 0, Qt::AlignVCenter);
        av->addWidget(row);
    }
    status_row(cal, cv, fit_line_, QStringLiteral("calFit"), clear_, QStringLiteral("calClear"));
    connect(clear_, &QPushButton::clicked, this, [this] {
        if (cleared) cleared();
    });
    v->addWidget(cal);

    // Reference (3.4): the graded HDR of this frame, loaded and fitted; the
    // file, the exposure it asks for, the residual, the codes it covered.
    QVBoxLayout* rv2 = nullptr;
    auto* ref = section(QStringLiteral("reference"), QStringLiteral("Reference"),
                        QStringLiteral("The graded HDR of this frame (EXR, PQ PNG, TIFF)."), rv2);
    auto* rrow = new QWidget(ref);
    rrow->setFixedHeight(34);
    auto* rrh = new QHBoxLayout(rrow);
    rrh->setContentsMargins(0, 0, 0, 0);
    rrh->setSpacing(8);
    ref_load_ = new QPushButton("Load\u2026", rrow);
    ref_load_->setObjectName("refLoad");
    ref_load_->setFixedHeight(32);
    connect(ref_load_, &QPushButton::clicked, this, [this] {
        if (load_reference) load_reference();
    });
    rrh->addWidget(ref_load_);
    ref_file_ = new QLabel(rrow);
    ref_file_->setObjectName("refFile");
    ref_file_->setProperty("role", "file");
    ref_file_->setProperty("nowrap", true);   // one line: the whole name is its tooltip
    ref_file_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    ref_file_->setFixedHeight(32);
    rrh->addWidget(ref_file_, 1);
    rv2->addWidget(rrow);
    ref_stats_ = new QWidget(ref);
    auto* sg = new QGridLayout(ref_stats_);
    sg->setContentsMargins(0, 4, 0, 0);
    sg->setHorizontalSpacing(12);
    sg->setVerticalSpacing(2);
    auto stat = [&](int col, const QString& key, QLabel*& value, const char* name) {
        auto* k = new QLabel(key, ref_stats_);
        k->setProperty("role", "note");
        k->setProperty("nowrap", true);
        value = new QLabel(ref_stats_);
        value->setObjectName(name);
        value->setProperty("role", "value");
        value->setProperty("nowrap", true);
        sg->addWidget(k, 0, col);
        sg->addWidget(value, 1, col);
        sg->setColumnStretch(col, 1);
    };
    stat(0, "Exposure", ref_exposure_, "refExposure");
    stat(1, "Residual \u00b5 \u00b7 p95", ref_residual_, "refResidual");
    stat(2, "Codes seen", ref_codes_, "refCodes");
    rv2->addWidget(ref_stats_);
    status_row(ref, rv2, ref_line_, QStringLiteral("refFit"), ref_clear_, QStringLiteral("refClear"));
    connect(ref_clear_, &QPushButton::clicked, this, [this] {
        if (reference_cleared) reference_cleared();
    });
    v->addWidget(ref);
    // 1.2.6 (user feedback: a cleaner UI, no function lost): the picker and its curve stay in
    // sight; the readouts, Calibrate and Reference are one click away (remembered).
    v->removeWidget(plot_);   // 1.5 final: the graph with the readouts, behind Details
    auto* fold = add_fold(v, this, QStringLiteral("sourceMore"), QStringLiteral("Curve details"),
                          {plot_, rows, cal, ref}, QStringLiteral("ui/sourceMoreOpen"));
    // 6 Dec 2026 (Ahmed: a better Source card): the two folds are one quiet row of links at the card's foot,
    // Curve details (the graph and its readouts) on the left and File report (every tag) on the right; it had two
    // controls both called "Details", one a big grey button.
    {
        const int at = v->indexOf(fold);
        auto* links = new QWidget(this);
        links->setObjectName("sourceLinks");
        auto* lh = new QHBoxLayout(links);
        lh->setContentsMargins(0, 0, 0, 0);
        lh->setSpacing(12);
        v->removeWidget(fold);
        fold->setParent(links);
        fold->setProperty("role", "link");
        fold->setFlat(true);
        fold->setCursor(Qt::PointingHandCursor);
        fold->setFocusPolicy(Qt::NoFocus);
        lh->addWidget(fold);
        // 1.5 row 45 (8 Dec 2026): Try curves, the frame through every curve of the menu, side by side
        strip_link_ = new QPushButton(QStringLiteral("Try curves \u25b8"), links);
        strip_link_->setObjectName("sourceTryCurves");
        strip_link_->setCheckable(true);
        strip_link_->setProperty("role", "link");
        strip_link_->setFlat(true);
        strip_link_->setCursor(Qt::PointingHandCursor);
        strip_link_->setFocusPolicy(Qt::NoFocus);
        strip_link_->setToolTip("This frame through every curve in the menu, side by side: click the one that looks "
                                "right. When you know how the SDR was made, that curve is the one to use");
        lh->addWidget(strip_link_);
        lh->addStretch(1);
        if (QWidget* old = details_btn_->parentWidget(); old && old->layout()) old->layout()->removeWidget(details_btn_);
        details_btn_->setParent(links);
        lh->addWidget(details_btn_);
        v->insertWidget(at, links);
        // the file report opens under the links, over the graph
        v->removeWidget(inspection_);
        v->insertWidget(at + 1, inspection_);
        // the strip opens right under the links
        strip_ = new QWidget(this);
        strip_->setObjectName("sourceCurveStrip");
        auto* sv = new QVBoxLayout(strip_);
        sv->setContentsMargins(0, 2, 0, 4);
        sv->setSpacing(4);
        auto* head = new QWidget(strip_);
        auto* hh = new QHBoxLayout(head);
        hh->setContentsMargins(0, 0, 0, 0);
        hh->setSpacing(6);
        strip_note_ = new QLabel(head);
        strip_note_->setObjectName("sourceCurveStripNote");
        strip_note_->setProperty("role", "note");
        strip_note_->setWordWrap(true);
        hh->addWidget(strip_note_, 1);
        auto ev_button = [&](const char* name, const QString& text, double ev) {
            auto* b = new QPushButton(text, head);
            b->setObjectName(name);
            b->setCheckable(true);
            b->setChecked(ev == strip_ev_);
            b->setFixedHeight(22);
            b->setToolTip(ev < 0 ? QStringLiteral("2 stops down: the highlights, where the curves differ most")
                                 : QStringLiteral("At the view's own exposure: the mid-tones and the shadows"));
            connect(b, &QPushButton::clicked, this, [this, ev] {
                strip_ev_ = ev;
                strip_ev_low_->setChecked(ev < 0);
                strip_ev_zero_->setChecked(ev >= 0);
                if (try_curves) try_curves(strip_ev_);
            });
            hh->addWidget(b);
            return b;
        };
        strip_ev_low_ = ev_button("sourceCurveStripEvLow", QStringLiteral("\u22122 EV"), -2.0);
        strip_ev_zero_ = ev_button("sourceCurveStripEvZero", QStringLiteral("0 EV"), 0.0);
        sv->addWidget(head);
        auto* scroll = new QScrollArea(strip_);
        scroll->setObjectName("sourceCurveStripScroll");
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setWidgetResizable(true);
        strip_tiles_ = new QWidget(scroll);
        strip_tiles_->setObjectName("sourceCurveStripTiles");
        auto* th = new QHBoxLayout(strip_tiles_);
        th->setContentsMargins(0, 0, 0, 0);
        th->setSpacing(6);
        th->addStretch(1);
        scroll->setWidget(strip_tiles_);
        sv->addWidget(scroll);
        strip_->hide();
        v->insertWidget(at + 1, strip_);
        connect(strip_link_, &QPushButton::toggled, this, [this](bool on) {
            strip_->setVisible(on);
            strip_link_->setText(on ? QStringLiteral("Try curves \u25be") : QStringLiteral("Try curves \u25b8"));
            if (on && try_curves) try_curves(strip_ev_);
        });
    }
    sync(SourceCurve::Unknown, {}, -1.0f);
}

bool SourcePanel::curve_strip_open() const { return strip_link_ && strip_link_->isChecked(); }

void SourcePanel::set_curve_strip(const std::vector<CurveStripTile>& tiles) {
    if (!strip_tiles_) return;
    auto* th = static_cast<QHBoxLayout*>(strip_tiles_->layout());
    for (auto& [c, b] : strip_buttons_) {
        th->removeWidget(b);
        b->deleteLater();
    }
    strip_buttons_.clear();
    if (tiles.empty()) {
        strip_note_->setText(QStringLiteral("Open a shot to try the curves on its frame."));
        return;
    }
    const QString ev = strip_ev_ < 0 ? QStringLiteral("\u22122 EV, the highlights") : QStringLiteral("0 EV");
    strip_note_->setText(QStringLiteral("This frame through each curve (%1). Click the one that looks right: "
                                        "it becomes the Source.").arg(ev));
    int at = 0;
    for (const auto& t : tiles) {
        if (t.picture.width <= 0 || t.picture.height <= 0) continue;
        const QImage img(t.picture.rgb.data(), t.picture.width, t.picture.height, t.picture.width * 3,
                         QImage::Format_RGB888);
        const QPixmap pm = QPixmap::fromImage(img.copy());
        const QString name = QString::fromUtf8(source_curve_label(t.curve).data(), int(source_curve_label(t.curve).size()));
        auto* b = new QToolButton(strip_tiles_);
        b->setObjectName(QStringLiteral("sourceCurveTile_") +
                         QString::fromUtf8(source_curve_id(t.curve).data(), int(source_curve_id(t.curve).size())));
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setCursor(Qt::PointingHandCursor);
        const int w = 128, h = std::max(1, int(std::lround(128.0 * t.picture.height / t.picture.width)));
        b->setIconSize(QSize(w, h));
        b->setIcon(QIcon(pm));
        b->setText(name);
        b->setToolTip(QString::fromUtf8(source_curve_detail(t.curve).data(), int(source_curve_detail(t.curve).size())));
        const SourceCurve curve = t.curve;
        connect(b, &QToolButton::clicked, this, [this, curve] {
            if (picked) picked(curve);
            sync_strip_checks();
        });
        th->insertWidget(at++, b);
        strip_buttons_.emplace_back(curve, b);
    }
    sync_strip_checks();
}

void SourcePanel::sync_strip_checks() {
    for (auto& [c, b] : strip_buttons_) b->setChecked(c == source_);
}

void SourcePanel::emit_anchor(int slot, int code) {
    if (!anchor_changed) return;
    bool ok = false;
    const double nits = rows_[slot].nits->text().toDouble(&ok);
    anchor_changed(slot, code, ok ? nits : 0.0);
}

void SourcePanel::set_armed(int slot) {
    armed_ = slot;
    for (int i = 0; i < kMaxCalibrationPoints; ++i) rows_[i].pick->setChecked(i == slot);
}

void SourcePanel::set_picked(int slot, int code) {
    if (slot < 0 || slot >= kMaxCalibrationPoints) return;
    rows_[slot].code->setText(QString::number(code));
    emit_anchor(slot, code);
}

void SourcePanel::sync(SourceCurve source, const std::vector<CalibrationPoint>& calibration, float corpus_ev,
                       const ReferenceFit& reference) {
    source_ = source;
    corpus_ev_ = corpus_ev;
    calibration_ = calibration;
    reference_ = reference;
    plot_->set_reference(reference);
    sync_suggestion();
    sync_strip_checks();   // 1.5 row 45: the tile of the curve in use is the one ticked
    const bool has_ref = !reference.empty();
    calibrate_->setEnabled(!has_ref);
    ref_stats_->setVisible(has_ref);
    ref_clear_->setEnabled(has_ref);
    if (has_ref) {
        {   // one line, elided in the middle; the whole path is the tooltip
            const QString f = QString::fromStdString(reference.file);
            ref_file_->setToolTip(f);
            ref_file_->setText(ref_file_->fontMetrics().elidedText(f, Qt::ElideMiddle, std::max(80, ref_file_->width() - 20)));
        }
        ref_file_->setProperty("state", "");
        const double ev = reference_exposure(reference, source, corpus_ev);
        ref_exposure_->setText((ev >= 0 ? "+" : "") + QString::number(ev, 'f', 2) + " st");
        ref_residual_->setText(QString::number(reference.residual_mean, 'f', 2) + " · " +
                               QString::number(reference.residual_p95, 'f', 2) + " st");
        ref_residual_->setProperty("state", reference.residual_p95 > 0.5 ? "warn" : "");
        ref_codes_->setText(QString::number(reference.codes_seen) + " / 256");
        ref_line_->setText(QString::fromStdString(reference_summary(reference, source, corpus_ev)));
    } else {
        ref_file_->setText(QStringLiteral("No file loaded"));
        ref_file_->setToolTip({});
        ref_file_->setProperty("state", "empty");
        ref_residual_->setProperty("state", "");
        ref_line_->setText(QStringLiteral("No reference: the anchors drive the fit."));
    }
    for (QLabel* l : {ref_file_, ref_residual_}) {
        l->style()->unpolish(l);
        l->style()->polish(l);
    }
    seg_->set_on(QString::fromUtf8(source_curve_id(source).data(), int(source_curve_id(source).size())));
    if (curve_combo_)
        curve_combo_->setCurrentIndex(std::max(0, curve_combo_->findData(QString::fromUtf8(source_curve_id(source).data(),
                                                                                           int(source_curve_id(source).size())))));
    plot_->set_source(source, corpus_ev);
    std::vector<CalibrationPoint> usable;
    for (const auto& c : calibration)
        if (c.nits > 0.0) usable.push_back(c);
    plot_->set_calibration(usable);
    syncing_ = true;
    for (int i = 0; i < kMaxCalibrationPoints; ++i) {
        Row& r = rows_[i];
        const CalibrationPoint c = i < int(calibration.size()) ? calibration[std::size_t(i)] : CalibrationPoint{};
        const bool has_code = i < int(calibration.size()) && c.code >= 0;
        r.code->setText(has_code ? QString::number(c.code) : QStringLiteral("\u2014"));
        if (!r.nits->hasFocus()) r.nits->setText(c.nits > 0.0 ? QString::number(c.nits, 'g', 6) : QString());
        if (c.nits > 0.0 && has_code) {
            const double st = std::log2(c.nits / std::max(source_code_nits(source, c.code, corpus_ev), 1e-9));
            r.delta->setText((st >= 0 ? "+" : "") + QString::number(st, 'f', 2) + " st");
        } else r.delta->clear();
        r.pick->setChecked(i == armed_);
    }
    syncing_ = false;
    const std::string summary = calibration_summary(usable, source, corpus_ev);
    fit_line_->setText(has_ref ? QStringLiteral("Replaced by the reference.")
                       : summary.empty() ? QStringLiteral("No anchors: the picker's curve is used.")
                                         : QString::fromStdString(summary));
    fit_line_->setProperty("state", summary.rfind("These anchors", 0) == 0 ? "bad" : "");
    fit_line_->style()->unpolish(fit_line_);
    fit_line_->style()->polish(fit_line_);
    clear_->setEnabled(!usable.empty() || !calibration.empty());
    // The readouts show the effective curve: the picker's, with the anchors
    // or the reference over it.
    std::vector<float> corr;
    if (has_ref) corr = reference_params(reference, source, corpus_ev);
    else if (!usable.empty() && calibration_is_monotone(usable, source, corpus_ev))
        corr = calibration_params(usable, source, corpus_ev);
    auto eff = [&](int code) {
        const double n = source_code_nits(source, code, corpus_ev);
        return corr.empty() ? n : n * std::exp2(double(corr[1 + std::size_t(code)]));
    };
    const double g = eff(118), w = eff(235), c = eff(255);
    grey_->setText(nits_text(g));
    white_->setText(nits_text(w));
    clip_->setText(nits_text(c));
    if ((source == SourceCurve::Unknown || source == SourceCurve::Aces) && corr.empty()) delta_->setText("identical");
    else
        delta_->setText(stops_text(g, source_code_nits(SourceCurve::Aces, 118, corpus_ev)) + " · " +
                        stops_text(w, source_code_nits(SourceCurve::Aces, 235, corpus_ev)) + " st");
}

void SourcePanel::set_compression_status(const QString& text, const QString& state, const QString& button) {
    if (!compression_line_) return;
    if (compression_line_->text() != text) static_cast<NoteLabel*>(compression_line_)->setText(text);
    compression_line_->setVisible(!text.isEmpty());   // 1.5 final: no empty line under the row
    if (compression_line_->property("state").toString() != state) {
        compression_line_->setProperty("state", state);
        compression_line_->style()->unpolish(compression_line_);
        compression_line_->style()->polish(compression_line_);
    }
    if (!button.isEmpty()) {   // 1.5 final: the row says Check, as a Settings row would
        compression_idle_text_ = button == QLatin1String("Check compression") ? QStringLiteral("Check") : button;
        if (!compression_stoppable_) compression_btn_->setText(compression_idle_text_);
    }
    // 1.5 final: the line lives in the Picture health card now (layout.cpp), another layout than this panel's: ask
    // every layout up to the rail for its new height, so a longer line pushes the Shadows row down, never under it.
    for (QWidget* w = compression_line_; w; w = w->parentWidget()) {
        w->updateGeometry();
        if (w->layout()) w->layout()->invalidate();
        if (w->objectName() == QLatin1String("recHealthCard")) break;
    }
}

void SourcePanel::set_compression_busy(bool busy, bool stoppable) {
    if (!compression_btn_) return;
    const bool stop = busy && stoppable;
    if (stop != compression_stoppable_) {
        if (stop && compression_idle_text_.isEmpty()) compression_idle_text_ = compression_btn_->text();
        compression_stoppable_ = stop;
        compression_btn_->setText(stop ? QStringLiteral("Stop") : compression_idle_text_.isEmpty() ? QStringLiteral("Check")
                                                                                                     : compression_idle_text_);
        compression_btn_->setToolTip(stop ? QStringLiteral("Stop the clean: the shot stays the original")
                                          : QStringLiteral("Measures JPEG and MP4 block artifacts on 5 frames of the shot. When "
                                                           "there are any, RUDRA cleans them into a lossless copy and uses that "
                                                           "copy as the shot; the original file is not touched"));
    }
    compression_btn_->setEnabled(!busy || stop);
}

}  // namespace rudra::app
