#include "log_panel.hpp"

#include "theme.hpp"
#include "widgets.hpp"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSettings>
#include <QStyle>
#include <QTextStream>
#include <QUrl>
#include <QVBoxLayout>

namespace rudra::app {

namespace {

constexpr std::size_t kMaxEntries = 5000;

QString level_word(LogPanel::Level l) {
    switch (l) {
    case LogPanel::Level::Error: return QStringLiteral("ERROR");
    case LogPanel::Level::Warning: return QStringLiteral("WARN");
    default: return QStringLiteral("INFO");
    }
}

QPushButton* small_button(const QString& text, const char* id, const QString& tip, QWidget* parent) {
    auto* b = new QPushButton(text, parent);
    b->setObjectName(QString::fromLatin1(id));
    b->setProperty("role", "log-tool");
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::NoFocus);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

}  // namespace

LogPanel::Level LogPanel::classify(const QString& text) {
    // Words that only a problem uses. "no " alone is too common ("no AI fill") to be one.
    static const QRegularExpression error(
        QStringLiteral("\\b(error|failed|failure|could not|couldn't|cannot|can't|crash(ed)?|was not opened|not opened|"
                       "refused|exception|fatal|died|corrupt)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression warning(
        QStringLiteral("\\b(warning|warn|missing|not found|skipped|skipping|timed out|timeout|retry(ing)?|fell back|"
                       "falls back|fallback|unsupported|not supported|clipped at decode|deprecated|retired)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    if (error.match(text).hasMatch()) return Level::Error;
    if (warning.match(text).hasMatch()) return Level::Warning;
    return Level::Info;
}

LogPanel::LogPanel(QWidget* parent) : QWidget(parent) {
    setObjectName("logPanel");
    setAttribute(Qt::WA_StyledBackground, true);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // ── the bar: always there ──
    bar_ = new QWidget(this);
    bar_->setObjectName("logBar");
    bar_->setAttribute(Qt::WA_StyledBackground, true);
    bar_->setFixedHeight(kBarHeight);
    bar_->setCursor(Qt::PointingHandCursor);
    bar_->setToolTip(QStringLiteral("The log: what RUDRA did and any problem it met. Click, or Ctrl+L, to open or fold"));
    bar_->installEventFilter(this);
    auto* bh = new QHBoxLayout(bar_);
    bh->setContentsMargins(12, 0, 8, 0);
    bh->setSpacing(8);
    chevron_ = new QLabel(QStringLiteral("▸"), bar_);
    chevron_->setObjectName("logChevron");
    chevron_->setProperty("role", "log-chevron");
    chevron_->setFixedWidth(10);
    bh->addWidget(chevron_);
    title_ = new QLabel(QStringLiteral("Log"), bar_);
    title_->setObjectName("logTitle");
    title_->setProperty("role", "log-title");
    bh->addWidget(title_);
    warn_badge_ = new QLabel(bar_);
    warn_badge_->setObjectName("logWarnCount");
    warn_badge_->setProperty("role", "log-badge");
    warn_badge_->setProperty("level", "warn");
    warn_badge_->setToolTip(QStringLiteral("Warnings: click to show only warnings and errors"));
    warn_badge_->installEventFilter(this);
    bh->addWidget(warn_badge_);
    err_badge_ = new QLabel(bar_);
    err_badge_->setObjectName("logErrorCount");
    err_badge_->setProperty("role", "log-badge");
    err_badge_->setProperty("level", "error");
    err_badge_->setToolTip(QStringLiteral("Errors: click to show only errors"));
    err_badge_->installEventFilter(this);
    bh->addWidget(err_badge_);
    last_ = new ElideLabel(QString(), QStringLiteral("logLast"), QStringLiteral("log-last"), Qt::ElideRight, bar_);
    last_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    bh->addWidget(last_, 1);

    // The tools, on the bar's right while the panel is open.
    tools_ = new QWidget(bar_);
    tools_->setObjectName("logTools");
    auto* th = new QHBoxLayout(tools_);
    th->setContentsMargins(0, 0, 0, 0);
    th->setSpacing(6);
    filter_seg_ = new Seg(QStringLiteral("logFilter"),
                          {{QStringLiteral("all"), QStringLiteral("All")},
                           {QStringLiteral("warn"), QStringLiteral("Warnings")},
                           {QStringLiteral("error"), QStringLiteral("Errors")}},
                          tools_);
    filter_seg_->setProperty("role", "seg");
    filter_seg_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    filter_seg_->set_on(QStringLiteral("all"));
    filter_seg_->clicked = [this](const QString& k) {
        filter_ = k == QLatin1String("error") ? 2 : k == QLatin1String("warn") ? 1 : 0;
        rebuild_view();
    };
    th->addWidget(filter_seg_);
    search_ = new QLineEdit(tools_);
    search_->setObjectName("logSearch");
    search_->setPlaceholderText(QStringLiteral("Filter the log"));
    search_->setClearButtonEnabled(true);
    search_->setFixedWidth(180);
    search_->setFixedHeight(24);
    connect(search_, &QLineEdit::textChanged, this, [this] { rebuild_view(); });
    th->addWidget(search_);
    auto* copy = small_button(QStringLiteral("Copy"), "logCopy", QStringLiteral("Copy the lines shown, with their time and level"), tools_);
    connect(copy, &QPushButton::clicked, this, [this] {
        QStringList out;
        for (const Entry& e : entries_)
            if (shows(e))
                out << QStringLiteral("%1  %2  %3  %4%5")
                           .arg(e.time.toString(QStringLiteral("HH:mm:ss.zzz")), level_word(e.level).leftJustified(5),
                                e.source.leftJustified(6), e.text, e.repeats > 1 ? QStringLiteral("  (×%1)").arg(e.repeats) : QString());
        QApplication::clipboard()->setText(out.join(QLatin1Char('\n')));
    });
    th->addWidget(copy);
    auto* save = small_button(QStringLiteral("Save…"), "logSave", QStringLiteral("Save the whole log as a text file"), tools_);
    connect(save, &QPushButton::clicked, this, [this] {
        const QString to = QFileDialog::getSaveFileName(this, QStringLiteral("Save the log"),
                                                        QStringLiteral("rudra-log-%1.txt")
                                                            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))),
                                                        QStringLiteral("Text (*.txt)"));
        if (to.isEmpty()) return;
        QFile f(to);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return;
        QTextStream s(&f);
        for (const Entry& e : entries_)
            s << e.time.toString(Qt::ISODateWithMs) << "  " << level_word(e.level).leftJustified(5) << "  "
              << e.source.leftJustified(6) << "  " << e.text << (e.repeats > 1 ? QStringLiteral("  (x%1)").arg(e.repeats) : QString())
              << '\n';
    });
    th->addWidget(save);
    auto* file = small_button(QStringLiteral("Log file"), "logOpenFile",
                              QStringLiteral("Show rudra.log, the file every session writes (for a support report)"), tools_);
    connect(file, &QPushButton::clicked, this, [this] {
        if (log_file_.isEmpty()) return;
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(log_file_).absolutePath()));
    });
    th->addWidget(file);
    auto* clr = small_button(QStringLiteral("Clear"), "logClear", QStringLiteral("Empty the panel (rudra.log keeps everything)"), tools_);
    connect(clr, &QPushButton::clicked, this, [this] { clear(); });
    th->addWidget(clr);
    tools_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    bh->addWidget(tools_, 0, Qt::AlignRight | Qt::AlignVCenter);
    v->addWidget(bar_);

    // ── the lines ──
    body_ = new QWidget(this);
    body_->setObjectName("logBody");
    auto* bv = new QVBoxLayout(body_);
    bv->setContentsMargins(8, 0, 8, 8);
    bv->setSpacing(0);
    view_ = new QPlainTextEdit(body_);
    view_->setObjectName("logView");
    view_->setReadOnly(true);
    view_->setLineWrapMode(QPlainTextEdit::NoWrap);
    view_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    view_->setFocusPolicy(Qt::ClickFocus);
    bv->addWidget(view_, 1);
    v->addWidget(body_, 1);

    QSettings st;
    open_height_ = std::clamp(st.value(QStringLiteral("ui/logPanelHeight"), 200).toInt(), 90, 900);
    set_open(st.value(QStringLiteral("ui/logPanelOpen"), false).toBool());
    update_bar();
}

void LogPanel::add(const QString& text, const QString& source) { add(text, classify(text), source); }

void LogPanel::add(const QString& text, Level level, const QString& source) {
    const QString t = text.trimmed();
    if (t.isEmpty()) return;
    // A multi-line message is one entry per line, so filter and search work on lines.
    const QStringList lines = t.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString& raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty()) continue;
        if (!entries_.empty() && entries_.back().text == line && entries_.back().source == source) {
            ++entries_.back().repeats;   // the same line again: counted on the line it was
            entries_.back().time = QDateTime::currentDateTime();
            if (open_) rebuild_view();
            continue;
        }
        Entry e;
        e.time = QDateTime::currentDateTime();
        e.level = level;
        e.source = source;
        e.text = line;
        entries_.push_back(std::move(e));
        if (logged) logged(level);
        if (entries_.size() > kMaxEntries) {
            entries_.erase(entries_.begin(), entries_.begin() + std::ptrdiff_t(entries_.size() - kMaxEntries));
            if (open_) rebuild_view();
        } else if (open_ && shows(entries_.back())) {
            QScrollBar* sb = view_->verticalScrollBar();
            const bool at_end = sb->value() >= sb->maximum() - 4;
            view_->appendHtml(line_html(entries_.back()));
            if (at_end) sb->setValue(sb->maximum());
        }
    }
    update_bar();
}

QString LogPanel::plain_text() const {
    QStringList out;
    out.reserve(int(entries_.size()));
    for (const Entry& e : entries_) out << e.text;
    return out.join(QLatin1Char('\n'));
}

QString LogPanel::last_line() const { return entries_.empty() ? QString() : entries_.back().text; }

int LogPanel::count(Level level) const {
    int n = 0;
    for (const Entry& e : entries_) n += e.level == level ? 1 : 0;
    return n;
}

void LogPanel::clear() {
    entries_.clear();
    view_->clear();
    update_bar();
}

void LogPanel::set_open(bool open) {
    open_ = open;
    body_->setVisible(open);
    tools_->setVisible(open);
    chevron_->setText(open ? QStringLiteral("▾") : QStringLiteral("▸"));
    setMinimumHeight(open ? kBarHeight + 60 : kBarHeight);
    setMaximumHeight(open ? QWIDGETSIZE_MAX : kBarHeight);
    QSettings().setValue(QStringLiteral("ui/logPanelOpen"), open);
    if (open) rebuild_view();
    update_bar();
    if (opened) opened(open);
}

void LogPanel::set_open_height(int h) {
    if (h < kBarHeight + 60) return;
    open_height_ = std::min(h, 900);
    QSettings().setValue(QStringLiteral("ui/logPanelHeight"), open_height_);
}

bool LogPanel::shows(const Entry& e) const {
    if (filter_ == 1 && e.level == Level::Info) return false;
    if (filter_ == 2 && e.level != Level::Error) return false;
    const QString q = search_ ? search_->text().trimmed() : QString();
    return q.isEmpty() || e.text.contains(q, Qt::CaseInsensitive) || e.source.contains(q, Qt::CaseInsensitive);
}

QString LogPanel::line_html(const Entry& e) const {
    const QString ink3 = theme_colour(QStringLiteral("ink-3")).name();
    const QString colour = e.level == Level::Error     ? theme_colour(QStringLiteral("bad")).name()
                           : e.level == Level::Warning ? theme_colour(QStringLiteral("gold")).name()
                                                       : theme_colour(QStringLiteral("ink-2")).name();
    QString html = QStringLiteral("<span style=\"color:%1\">%2</span>&nbsp;&nbsp;<span style=\"color:%3;font-weight:600\">%4</span>"
                                  "&nbsp;&nbsp;<span style=\"color:%1\">%5</span>&nbsp;&nbsp;<span style=\"color:%3\">%6</span>")
                       .arg(ink3, e.time.toString(QStringLiteral("HH:mm:ss")), colour,
                            level_word(e.level).leftJustified(5).replace(QLatin1Char(' '), QStringLiteral("&nbsp;")),
                            e.source.leftJustified(6).replace(QLatin1Char(' '), QStringLiteral("&nbsp;")), e.text.toHtmlEscaped());
    if (e.repeats > 1) html += QStringLiteral("&nbsp;&nbsp;<span style=\"color:%1\">×%2</span>").arg(ink3).arg(e.repeats);
    return html;
}

void LogPanel::rebuild_view() {
    if (!view_) return;
    view_->clear();
    QStringList html;
    for (const Entry& e : entries_)
        if (shows(e)) html << line_html(e);
    if (!html.isEmpty()) view_->appendHtml(html.join(QStringLiteral("<br>")));
    view_->verticalScrollBar()->setValue(view_->verticalScrollBar()->maximum());
}

void LogPanel::update_bar() {
    const int w = count(Level::Warning), e = count(Level::Error);
    warn_badge_->setText(QStringLiteral("⚠ %1").arg(w));
    warn_badge_->setVisible(w > 0);
    err_badge_->setText(QStringLiteral("✖ %1").arg(e));
    err_badge_->setVisible(e > 0);
    // Folded, the bar shows the last line; open, the lines are there and the bar holds the tools.
    last_->setVisible(!open_);
    if (!entries_.empty()) {
        const Entry& l = entries_.back();
        last_->setText(l.time.toString(QStringLiteral("HH:mm:ss")) + QStringLiteral("  ") + l.text);
        last_->setProperty("level", l.level == Level::Error ? "error" : l.level == Level::Warning ? "warn" : "info");
    } else {
        last_->setText(QStringLiteral("Nothing logged yet"));
        last_->setProperty("level", "info");
    }
    last_->style()->unpolish(last_);
    last_->style()->polish(last_);
}

bool LogPanel::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton) {
        if (o == warn_badge_ || o == err_badge_) {
            const bool errors = o == err_badge_;
            filter_ = errors ? 2 : 1;
            filter_seg_->set_on(errors ? QStringLiteral("error") : QStringLiteral("warn"));
            if (!open_) set_open(true);
            else rebuild_view();
            return true;
        }
        if (o == bar_) {
            // A click on the tools is theirs; anywhere else on the bar folds or opens.
            const QPoint at = static_cast<QMouseEvent*>(e)->position().toPoint();
            if (!(tools_->isVisible() && tools_->geometry().contains(at))) toggle();
            return true;
        }
    }
    return QWidget::eventFilter(o, e);
}

}  // namespace rudra::app
