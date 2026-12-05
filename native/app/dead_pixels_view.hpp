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
    void show_result(const QImage& frame, int src_w, int src_h, std::vector<DeadPixel> pixels, int frames_read,
                     bool fixed, const QString& title);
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

    std::function<void(bool on)> fix_changed;   // Fix N pixels / Undo the fix
    std::function<void()> closed;

protected:
    void paintEvent(class QPaintEvent* e) override;
    void mousePressEvent(class QMouseEvent* e) override;
    void resizeEvent(class QResizeEvent* e) override;
    void keyPressEvent(class QKeyEvent* e) override;

private:
    void sync_panel();
    QImage fixed_frame() const;

    bool active_ = false, after_ = false, fixed_ = false, busy_ = false;
    QImage frame_, frame_fixed_;
    int src_w_ = 0, src_h_ = 0, frames_ = 0, sel_ = -1;
    std::vector<DeadPixel> pixels_;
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
    QLabel* foot_ = nullptr;
    friend class DeadPixelLoupe;
};

}  // namespace rudra::app
