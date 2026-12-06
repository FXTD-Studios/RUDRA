#pragma once
// The dead pixel fixer's page (1.5 final, 4 Dec 2026, design audit approved by Ahmed). A page of the viewer stack,
// as the pixel check is: the frame on screen with a ring round each pixel the finder kept (rudra/core/dead_pixels.hpp),
// Before | After over the picture, and on the right the list (hot, stuck, dead, where), the chosen one magnified 9 x 9
// before and after, "Watch for new ones on every import" and Fix N pixels in every frame. The fix is kept with the shot
// and carried into every frame the app decodes (the viewer, the masters); the source file is never changed.
#include <QImage>
#include <QWidget>

#include <functional>
#include <vector>

#include "rudra/core/dead_pixels.hpp"

class QLabel;
class QPushButton;
class QCheckBox;
class QVBoxLayout;

namespace rudra::app {

class DeadPixelLoupe;

class DeadPixelView : public QWidget {
public:
    explicit DeadPixelView(QWidget* parent = nullptr);
    // The frame on screen (8-bit RGB codes, the frame's own size or a fitted preview of `src_w` x `src_h`), what the
    // finder found on the shot, how many frames it read, and whether the fix is on.
    // 5 Dec 2026 (accuracy review): a spot the finder cannot tell from the scene (DeadPixel::doubt: its surroundings do
    // not move, or it is one of a group) is marked in the list and left out of the fix until the user adds it ("Fix this
    // one" under the loupes). With the fix on, the spots in `fixed_list` are the ones in it.
    void show_result(const QImage& frame, int src_w, int src_h, std::vector<DeadPixel> pixels, int frames_read,
                     bool fixed, const QString& title, const std::vector<DeadPixel>& fixed_list = {});
    // The spots the fix takes out: every sure one, and the doubted ones the user added.
    std::vector<DeadPixel> chosen() const;
    // The finder could not tell (DeadPixelFinder::crowded: so many small spots stay put that the shot barely moves):
    // the page says so instead of "no dead pixels found". Set before show_result.
    void set_undecided(bool on) { undecided_ = on; }
    bool included(int i) const { return i >= 0 && i < int(include_.size()) && include_[std::size_t(i)]; }
    void set_included(int i, bool on);
    void show_busy(const QString& title);   // reading frames
    void stop();
    bool active() const { return active_; }
    bool showing_after() const { return after_; }
    void set_after(bool on);
    int selected() const { return sel_; }
    void select(int i);
    const std::vector<DeadPixel>& pixels() const { return pixels_; }
    QRectF picture_rect() const;
    QPointF on_screen(const DeadPixel& d) const;

    std::function<void(bool on)> fix_changed;   // Fix N pixels / Undo the fix (and a change to what is in it, while on)
    // 5 Dec 2026: a spot added by hand (a click on a pixel the finder did not list): the page's whole list now.
    std::function<void(const std::vector<DeadPixel>&)> pixels_changed;
    // Adds the spot at the frame's pixel (fx, fy) (the frame on the page, which may be a fitted preview): the pixel near
    // it that stands out most (dead_pixel_at), ticked. False when nothing there stands out, or the page is busy.
    bool add_at(int fx, int fy);
    int source_width() const { return src_w_; }
    int source_height() const { return src_h_; }
    std::function<void()> closed;

protected:
    void paintEvent(class QPaintEvent* e) override;
    void mousePressEvent(class QMouseEvent* e) override;
    void resizeEvent(class QResizeEvent* e) override;
    void keyPressEvent(class QKeyEvent* e) override;

private:
    void sync_panel();
    void rebuild_rows();
    QImage fixed_frame() const;

    bool active_ = false, after_ = false, fixed_ = false, busy_ = false, undecided_ = false;
    QImage frame_, frame_fixed_;
    int src_w_ = 0, src_h_ = 0, frames_ = 0, sel_ = -1;
    std::vector<DeadPixel> pixels_;
    std::vector<char> include_;   // per spot: in the fix
    QString title_;
    QWidget* panel_ = nullptr;
    QLabel *head_ = nullptr, *intro_ = nullptr, *sel_title_ = nullptr;
    QWidget* list_ = nullptr;
    QVBoxLayout* list_layout_ = nullptr;
    QWidget* loupes_ = nullptr;
    DeadPixelLoupe *loupe_before_ = nullptr, *loupe_after_ = nullptr;
    QPushButton *go_ = nullptr, *side_before_ = nullptr, *side_after_ = nullptr;
    QWidget* sides_ = nullptr;
    QCheckBox* watch_ = nullptr;
    QCheckBox* include_box_ = nullptr;   // "Fix this one", under the loupes
    QLabel* doubt_ = nullptr;            // why the chosen spot could be the scene
    QLabel* foot_ = nullptr;
    friend class DeadPixelLoupe;
};

}  // namespace rudra::app
