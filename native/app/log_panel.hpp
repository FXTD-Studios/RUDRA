#pragma once
// The Log panel (1.5, 4 Dec 2026, Ahmed: "create a log panel down to add any logs there").
//
// One console along the bottom of the window, under the viewer, the rails and the Batch page, as Resolve's and
// Nuke's consoles are: every line RUDRA logs (MainWindow::log), the engine's and Qt's warnings, each with its time,
// its level and where it came from. Folded it is a 30 px bar with the last line and the warning and error counts;
// open (click the bar, or Ctrl+L) it has a filter (All, Warnings, Errors), a search box, Copy, Save, the log file
// and Clear. Opened or folded and its height are remembered (ui/logPanelOpen, ui/logPanelHeight).

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <vector>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QToolButton;

namespace rudra::app {

class Seg;

class LogPanel : public QWidget {
public:
    enum class Level { Info, Warning, Error };
    struct Entry {
        QDateTime time;
        Level level = Level::Info;
        QString source;   // "app", "engine", "qt"
        QString text;
        int repeats = 1;   // the same line again at once: counted, not repeated
    };

    explicit LogPanel(QWidget* parent = nullptr);

    // A line; Info lines that read as a problem ("failed", "could not", "not opened", ...) are raised to a warning or
    // an error, so the counts mean something without every caller saying.
    void add(const QString& text, const QString& source = QStringLiteral("app"));
    void add(const QString& text, Level level, const QString& source);
    static Level classify(const QString& text);

    // Every message, one per line, as logged (no time, no level): what Copy plain gives, and what the tests read.
    QString plain_text() const;
    QString last_line() const;
    const std::vector<Entry>& entries() const { return entries_; }
    int count(Level level) const;
    void clear();

    bool is_open() const { return open_; }
    void set_open(bool open);
    void toggle() { set_open(!open_); }
    void set_log_file(const QString& path) { log_file_ = path; }

    // The height the panel asks for when open; the window keeps it in a splitter.
    int open_height() const { return open_height_; }
    void set_open_height(int h);
    std::function<void(bool open)> opened;   // the window resizes its splitter
    std::function<void(Level level)> logged;  // 1.5 final: a warning or error brings the folded bar back

    static constexpr int kBarHeight = 30;

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    bool shows(const Entry& e) const;
    QString line_html(const Entry& e) const;
    void rebuild_view();
    void update_bar();

    std::vector<Entry> entries_;
    int filter_ = 0;   // 0 all, 1 warnings and errors, 2 errors
    bool open_ = false;
    int open_height_ = 200;
    QString log_file_;
    QWidget* bar_ = nullptr;
    QWidget* body_ = nullptr;
    QLabel *chevron_ = nullptr, *title_ = nullptr, *last_ = nullptr, *warn_badge_ = nullptr, *err_badge_ = nullptr;
    QWidget* tools_ = nullptr;
    Seg* filter_seg_ = nullptr;
    QLineEdit* search_ = nullptr;
    QPlainTextEdit* view_ = nullptr;
};

}  // namespace rudra::app
