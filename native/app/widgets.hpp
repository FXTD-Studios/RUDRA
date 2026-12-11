#pragma once
// The page's small controls as Qt widgets (Phase 3 step 4). Each carries the
// page's id as its object name and the page's class as its "role", so
// app/theme/studio.qss styles it the way ui/theme.css styles the element.

#include <QColor>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

#include <cstdint>
#include <functional>
#include <vector>

class QButtonGroup;
class QKeyEvent;

namespace rudra::app {

// .seg: a row of buttons, one of which may be "on".
class Seg : public QWidget {
public:
    // columns > 0 lays the buttons out as a grid that many wide (the Source
    // picker's six); 0 is the page's single row.
    Seg(const QString& id, const std::vector<std::pair<QString, QString>>& buttons, QWidget* parent = nullptr,
        bool exclusive = true, int columns = 0);
    QPushButton* button(const QString& key) const;   // by its data-* value
    void set_on(const QString& key);                  // the one that is on ("" for none)
    QString on() const;
    std::function<void(const QString&)> clicked;     // with the button's key
    std::vector<QPushButton*> buttons() const { return buttons_; }

private:
    std::vector<QPushButton*> buttons_;
    std::vector<QString> keys_;
};

// .check, as the Pro boards draw it: the label, its hint under it, and a
// switch on the right; clicking anywhere toggles.
class CheckRow : public QWidget {
public:
    CheckRow(const QString& id, const QString& label, const QString& hint_id, const QString& hint,
             QWidget* parent = nullptr);
    void set_on(bool on);
    bool on() const { return on_; }
    void set_hint(const QString& h);
    QLabel* label() const { return label_; }
    QLabel* hint() const { return hint_; }
    std::function<void()> clicked;

protected:
    void mousePressEvent(class QMouseEvent* e) override;
    void paintEvent(class QPaintEvent* e) override;

private:
    QLabel* label_ = nullptr;
    QLabel* hint_ = nullptr;
    bool on_ = false;
};

// A wrapped note whose height is its text's at the width it has (9 Nov 2026). QLabel's own
// heightForWidth can come up a line short in a pinned column, and the note was drawn under
// its neighbours.
class NoteLabel : public QLabel {
public:
    NoteLabel(const QString& text, const QString& id, const QString& role, QWidget* parent = nullptr);
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    void setText(const QString& t);   // not virtual in QLabel: call it on a NoteLabel*

protected:
    void resizeEvent(QResizeEvent* e) override;
};

// A one-line label that elides when its row is too narrow (14 Nov 2026): the pipeline strip's
// segments were cut mid-word ("ACES 2.0 SDR 1C", "— clippe"). text() stays whole; the
// full text shows on hover while it is elided.
class ElideLabel : public QLabel {
public:
    ElideLabel(const QString& text, const QString& id, const QString& role,
               Qt::TextElideMode mode = Qt::ElideRight, QWidget* parent = nullptr);
    QSize minimumSizeHint() const override;
    bool elided() const;

protected:
    void paintEvent(QPaintEvent* e) override;
    bool event(QEvent* e) override;

private:
    QRect text_rect() const;
    Qt::TextElideMode mode_;
};

// A path field that elides in the middle while it is not being edited (14 Nov 2026): the
// shots rail showed "ned\Downloads\09V.mp4", the start cut mid-word. text() stays whole.
class PathEdit : public QLineEdit {
public:
    using QLineEdit::QLineEdit;

protected:
    void paintEvent(QPaintEvent* e) override;
};

// 1.5 final (Ahmed, 5 Dec 2026: "make the prompt section bigger"): a prompt box of a few lines, wrapped, the whole
// prompt in sight. `finished` when it loses the focus or on Ctrl+Enter (as a line edit's editingFinished).
class PromptEdit : public QPlainTextEdit {
public:
    explicit PromptEdit(QWidget* parent = nullptr, int lines = 4);
    QString text() const { return toPlainText().simplified(); }   // one prompt: line breaks are spaces
    void setText(const QString& t) { setPlainText(t); }
    std::function<void()> finished;

protected:
    void focusOutEvent(QFocusEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
};

// .plabel: a panel label with an optional note on the right.
QWidget* panel_label(const QString& text, const QString& note = {}, const QString& note_id = {},
                     QWidget* parent = nullptr);

// The timeline (1.5, 4 Dec 2026, Ahmed: "a better timeline, like industry level"; direction A of the three mockups,
// compact, a viewer's scrub bar as in Nuke or Resolve's Color page). One shot, drawn in rows:
//   ruler     timecode at the shot's rate, frame ticks that thin out with the zoom; the markers' flags on it
//             (hover for the note, double-click to edit, right-click for colour or remove)
//   filmstrip thumbnails of the shot as frames arrive; outside in/out dimmed, the in and out edges in gold
//   lanes     thin bars: clipped highlights, crushed shadows, AI fill, cached (each can be hidden)
// The in and out points drag by their edges. Ctrl+wheel zooms around the pointer; the wheel pans a zoomed view
// (+ / - and Shift+Z with focus). A press seeks (seek, 0..1 of the whole shot); right-click is the menu.
// With focus (a click), I / O / M / J / K / L, the arrows, Home / End go to key_pressed first.
// Simple (compact): the ruler, the filmstrip and one lane, as before.
// The name stays ScrubBar: the window, the learned route and the tests know it by it.
class ScrubBar : public QWidget {
public:
    explicit ScrubBar(QWidget* parent = nullptr);
    void set_position(double f);
    double position() const { return pos_; }
    void set_count(int n);                          // frames in the shot; clears thumbnails, flags, in/out and markers
    int count() const { return count_; }
    void set_fps(double fps) { fps_ = fps > 0 ? fps : 24.0; update(); }
    void set_thumb(int frame, const QImage& small);
    enum class Lane : std::uint8_t { None, Highlights, Shadows };
    void set_lane(int frame, Lane l);
    Lane lane(int frame) const;
    // 1.5: what each frame is (a frame can be several).
    enum Flag : std::uint8_t { Highlights = 1, Shadows = 2, AiFill = 4, Cached = 8, DiskCached = 16 };   // DiskCached: drawn in the cache lane, dimmer
    void set_flag(int frame, Flag f, bool on);
    bool has(int frame, Flag f) const;
    void set_lane_visible(Flag f, bool on);
    bool lane_visible(Flag f) const { return (lanes_shown_ & f) != 0; }
    void set_compact(bool on);                      // Simple: ruler, picture and one lane only
    // The graph's values: % of the picture clipped and crushed at a frame (NaN: not measured yet).
    void set_measure(int frame, double clipped_pct, double crushed_pct);
    double clipped_at(int frame) const;
    double crushed_at(int frame) const;
    bool compact() const { return compact_; }
    // In and out (-1: none) and markers.
    void set_in_out(int in, int out);
    int in_point() const { return in_; }
    int out_point() const { return out_; }
    struct Marker {
        int frame = 0;
        QColor colour;
        QString note;
        QString who;        // who put it there (the account name)
        qint64 added = 0;   // when (ms since the epoch)
    };
    void set_markers(std::vector<Marker> m);
    const std::vector<Marker>& markers() const { return markers_; }
    // 1.5 (10 Dec 2026): the Reflection keys' frames, small diamonds at the ruler's foot (not markers: not edited here).
    void set_keys(std::vector<int> frames);
    const std::vector<int>& keys() const { return keys_; }
    // The view: frames va..vb across the width (fit: 0..count-1).
    void fit();
    void zoom_by(double factor, double around = -1.0);   // around a frame (-1: the playhead)
    void set_zoom(double frames_shown, double around = -1.0);
    double frames_shown() const { return vb_ - va_; }
    bool zoomed() const { return count_ > 1 && (va_ > 0.01 || vb_ < count_ - 1 - 0.01); }
    std::function<void(double)> seek;
    std::function<void()> released;   // 1.3.2: the press or drag that sought has ended
    std::function<void(int frame)> mark_in, mark_out, add_marker;
    std::function<void()> clear_in_out;
    std::function<void(int in, int out)> in_out_dragged;
    std::function<void(int index)> edit_marker, remove_marker;
    std::function<void(int index, QColor c)> recolour_marker;
    std::function<bool(QKeyEvent* e)> key_pressed;   // true: taken
    std::function<void()> view_changed;              // zoomed or panned
    QSize sizeHint() const override { return {400, 172}; }
    int frame_at(double x) const;     // 1.3.2: the frame under x
    double x_of(double frame) const;
    // The rows' tops and heights.
    struct Row {
        const char* key;
        double y, h;
    };
    std::vector<Row> rows() const;
    static QString timecode(int frame, double fps);   // 01:00:00:00 at the frame

protected:
    void paintEvent(class QPaintEvent* e) override;
    void mousePressEvent(class QMouseEvent* e) override;
    void mouseMoveEvent(class QMouseEvent* e) override;
    void mouseReleaseEvent(class QMouseEvent* e) override;
    void mouseDoubleClickEvent(class QMouseEvent* e) override;
    void wheelEvent(class QWheelEvent* e) override;
    void contextMenuEvent(class QContextMenuEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void keyPressEvent(class QKeyEvent* e) override;
    bool event(QEvent* e) override;

private:
    int marker_at(const QPointF& p) const;
    void clamp_view();
    double pos_ = 0.0, fps_ = 24.0, va_ = 0.0, vb_ = 0.0;
    int count_ = 0, in_ = -1, out_ = -1, hover_ = -1, drag_ = 0;   // drag_: 0 seek, 1 in, 2 out, 3 overview
    int selected_marker_ = -1;
    bool compact_ = false;
    std::uint8_t lanes_shown_ = Highlights | Shadows | AiFill | Cached;
    std::vector<QImage> thumbs_;
    std::vector<std::uint8_t> flags_;
    std::vector<float> clipped_, crushed_;
    std::vector<Marker> markers_;
    std::vector<int> keys_;
};

// 1.5: the shuttle in the timeline's bar: J K L as keys, the one in use lit, and the speed (> 2x).
class ShuttleMeter : public QWidget {
public:
    explicit ShuttleMeter(QWidget* parent = nullptr);
    void set_speed(int speed, bool playing);   // -4..4 frames a tick; playing forward at 0 shows 1x
    int speed() const { return speed_; }
    QSize sizeHint() const override { return {124, 28}; }

protected:
    void paintEvent(class QPaintEvent* e) override;

private:
    int speed_ = 0;
    bool playing_ = false;
};

// The clip bar under the frame stats (paintClipBar): red for what the SDR
// lost, amber after it for where the network acted, as widths of the bar.
class ClipBar : public QWidget {
public:
    explicit ClipBar(QWidget* parent = nullptr);
    void set(double clipped_pct, double mask_pct);
    QWidget* lost() const { return i_; }
    QWidget* acted() const { return u_; }

protected:
    void resizeEvent(class QResizeEvent* e) override;

private:
    void place();
    QWidget *i_ = nullptr, *u_ = nullptr;
    double i_w_ = 0, u_l_ = 0, u_w_ = 0;
};

// The icon rail's buttons and the transport's, drawn as the page's SVGs are.
class IconButton : public QToolButton {
public:
    // 16 Nov 2026 (1.2.5): the window's caption buttons (Menu, Minimise, Maximise, Restore, Close)
    // are drawn here too, not taken from a font (title_bar.cpp), and Check opens Check this computer.
    enum class Glyph { Media, Scopes, Inspector, Help, Prev, Play, Pause, Next, Sidebar, Probe, Export,
                       Menu, Minimise, Maximise, Restore, Close, Check };
    IconButton(const QString& id, Glyph g, const QString& title, QWidget* parent = nullptr);
    void set_glyph(Glyph g);
    Glyph glyph() const { return glyph_; }
    void set_on(bool on);
    bool on() const { return on_; }
    // A small dot at the top right, in the theme's warning colour: something wants a look.
    void set_attention(bool on);
    bool attention() const { return attention_; }

protected:
    void paintEvent(class QPaintEvent* e) override;

private:
    Glyph glyph_;
    bool on_ = false;
    bool attention_ = false;
};

// 1.2.6 (user feedback: a cleaner UI, no function lost): the settings most shots never touch,
// behind one "Title \u25b8" button in their card. The widgets keep their names and state; they
// move into a box that the button shows and hides. Whether it is open is remembered under
// `settings_key`. Placed where the first of `moved` was in `into`.
QPushButton* add_fold(QVBoxLayout* into, QWidget* parent, const QString& id, const QString& title,
                      const std::vector<QWidget*>& moved, const QString& settings_key, bool at_end = false);

}  // namespace rudra::app
