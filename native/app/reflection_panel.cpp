// 1.5 (5 Dec 2026): Reflection in the app. A reflection on glass is dimmed inside a window the artist draws on the
// viewer (automatic detection missed its gate: configs/experiments/step24_reflection_detector_1_5.json). The split is
// core/reflection.hpp's, through deliver ReflectionRequest in grade_master, so the viewer, the masters, the movie
// export, Batch and the command line all make the same picture. Reflection at 100 %, no Glass and the Picture view are
// the master bit for bit: the viewer then shows its own GPU picture as before.
#include "main_window.hpp"
#include "widgets.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "rudra/core/baseline.hpp"
#include "rudra/deliver/master.hpp"
#ifdef RUDRA_APP_VIEWER
#include "rudra/render/viewer_window.hpp"
#endif

namespace rudra::app {

namespace {

QDoubleSpinBox* spin(QWidget* parent, const QString& id, double lo, double hi, double step, int decimals, const QString& suffix,
                     const QString& tip) {
    auto* s = new QDoubleSpinBox(parent);
    s->setObjectName(id);
    s->setRange(lo, hi);
    s->setSingleStep(step);
    s->setDecimals(decimals);
    s->setSuffix(suffix);
    s->setToolTip(tip);
    s->setKeyboardTracking(false);
    return s;
}

}  // namespace

void MainWindow::build_reflection_card(QWidget* parent, QVBoxLayout* into) {
    refl_card_ = parent;
    auto* intro = new QLabel("Dims a reflection on glass (a shop window, a watch, a screen) inside a window you draw. "
                             "At 100 % the picture is unchanged.", parent);
    intro->setObjectName("reflIntro");
    intro->setProperty("role", "note");
    intro->setWordWrap(true);
    into->addWidget(intro);

    auto* top = new QHBoxLayout();
    refl_on_ = new QCheckBox("Reflection window", parent);
    refl_on_->setObjectName("reflOn");
    refl_on_->setToolTip("Turn the window on: inside it, the reflection is split from what is under the glass");
    top->addWidget(refl_on_, 1);
    refl_shape_ = new QComboBox(parent);
    refl_shape_->setObjectName("reflShape");
    refl_shape_->addItem("Ellipse", "ellipse");
    refl_shape_->addItem("Rectangle", "rectangle");
    top->addWidget(refl_shape_);
    refl_draw_ = new QPushButton("Draw", parent);
    refl_draw_->setObjectName("reflDraw");
    refl_draw_->setCheckable(true);
    refl_draw_->setToolTip("Drag on the picture from one corner of the glass to the other");
    top->addWidget(refl_draw_);
    into->addLayout(top);

    auto* amt = new QHBoxLayout();
    auto* al = new QLabel("Reflection", parent);
    al->setObjectName("reflAmountLabel");
    amt->addWidget(al);
    refl_amount_ = new QSlider(Qt::Horizontal, parent);
    refl_amount_->setObjectName("reflAmount");
    refl_amount_->setRange(0, 100);
    refl_amount_->setToolTip("How much of the reflection stays: 100 % the picture as it is, 0 % removed");
    amt->addWidget(refl_amount_, 1);
    refl_amount_val_ = new QLabel("100 %", parent);
    refl_amount_val_->setObjectName("reflAmountValue");
    refl_amount_val_->setMinimumWidth(44);
    amt->addWidget(refl_amount_val_);
    into->addLayout(amt);

    auto* glass = new QHBoxLayout();
    refl_glass_ = new QCheckBox("Follows Exposure like glass", parent);
    refl_glass_->setObjectName("reflGlass");
    refl_glass_->setToolTip("With Exposure below 0, the reflection falls faster than the rest, as on real glass");
    glass->addWidget(refl_glass_, 1);
    refl_falloff_ = spin(parent, "reflFalloff", 0.0, 6.0, 0.5, 1, " st/st", "Stops of reflection lost per stop of exposure");
    glass->addWidget(refl_falloff_);
    into->addLayout(glass);

    auto* show = new QHBoxLayout();
    auto* sl = new QLabel("Show", parent);
    show->addWidget(sl);
    refl_view_ = new QComboBox(parent);
    refl_view_->setObjectName("reflView");
    refl_view_->addItem("Picture", "picture");
    refl_view_->addItem("Under the glass", "base");
    refl_view_->addItem("Reflection only", "specular");
    refl_view_->setToolTip("Check the split: what is under the glass, or the reflection alone. Masters use it too");
    show->addWidget(refl_view_, 1);
    into->addLayout(show);

    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(8);
    refl_cx_ = spin(parent, "reflCx", -50.0, 150.0, 1.0, 1, " %", "Centre across the picture");
    refl_cy_ = spin(parent, "reflCy", -50.0, 150.0, 1.0, 1, " %", "Centre down the picture");
    refl_w_ = spin(parent, "reflW", 0.5, 200.0, 1.0, 1, " %", "Width, a share of the picture's width");
    refl_h_ = spin(parent, "reflH", 0.5, 200.0, 1.0, 1, " %", "Height, a share of the picture's height");
    refl_angle_ = spin(parent, "reflAngle", -180.0, 180.0, 1.0, 0, QStringLiteral("°"), "Rotation, clockwise");
    refl_feather_ = spin(parent, "reflFeather", 0.0, 50.0, 0.5, 1, " %", "Soft edge, a share of the picture's height");
    const std::pair<const char*, QDoubleSpinBox*> cells[] = {{"X", refl_cx_}, {"Y", refl_cy_}, {"W", refl_w_},
                                                             {"H", refl_h_}, {"Angle", refl_angle_}, {"Edge", refl_feather_}};
    for (int i = 0; i < 6; ++i) {
        grid->addWidget(new QLabel(cells[i].first, parent), i / 2, (i % 2) * 2);
        grid->addWidget(cells[i].second, i / 2, (i % 2) * 2 + 1);
    }
    into->addLayout(grid);
    refl_status_ = new QLabel(parent);
    refl_status_->setObjectName("reflStatus");
    refl_status_->setProperty("role", "note");
    refl_status_->setWordWrap(true);
    into->addWidget(refl_status_);

    // Every control writes the whole state back: one undo step per change (a slider: one per drag).
    auto commit = [this](bool undo_step) {
        if (refl_syncing_) return;
        ReflectionState r = session_.grade.reflection;
        r.enabled = refl_on_->isChecked();
        r.window.ellipse = refl_shape_->currentData().toString() == "ellipse";
        r.amount = refl_amount_->value() / 100.0;
        r.glass = refl_glass_->isChecked();
        r.glass_falloff = refl_falloff_->value();
        r.view = refl_view_->currentData().toString().toStdString();
        r.window.cx = float(refl_cx_->value() / 100.0), r.window.cy = float(refl_cy_->value() / 100.0);
        r.window.w = float(refl_w_->value() / 100.0), r.window.h = float(refl_h_->value() / 100.0);
        r.window.angle_deg = float(refl_angle_->value()), r.window.feather = float(refl_feather_->value() / 100.0);
        if (undo_step) session_.set_reflection(r);
        else session_.reflection_input(r);
    };
    connect(refl_on_, &QCheckBox::toggled, this, [commit] { commit(true); });
    connect(refl_shape_, &QComboBox::currentIndexChanged, this, [commit] { commit(true); });
    connect(refl_glass_, &QCheckBox::toggled, this, [commit] { commit(true); });
    connect(refl_view_, &QComboBox::currentIndexChanged, this, [commit] { commit(true); });
    for (auto* s : {refl_falloff_, refl_cx_, refl_cy_, refl_w_, refl_h_, refl_angle_, refl_feather_})
        connect(s, &QDoubleSpinBox::valueChanged, this, [commit] { commit(true); });
    connect(refl_amount_, &QSlider::sliderPressed, this, [this] { session_.reflection_press(); });
    connect(refl_amount_, &QSlider::valueChanged, this, [this, commit](int v) {
        refl_amount_val_->setText(QStringLiteral("%1 %").arg(v));
        if (!refl_amount_->isSliderDown()) commit(true);   // a key or a click on the track
        else commit(false);
    });
    connect(refl_draw_, &QPushButton::toggled, this, [this](bool on) { set_reflection_drawing(on); });
    sync_reflection_card();
}

void MainWindow::sync_reflection_card() {
    if (!refl_card_) return;
    const ReflectionState& r = session_.grade.reflection;
    refl_syncing_ = true;
    refl_on_->setChecked(r.enabled);
    refl_shape_->setCurrentIndex(r.window.ellipse ? 0 : 1);
    if (!refl_amount_->isSliderDown()) refl_amount_->setValue(int(std::lround(r.amount * 100.0)));
    refl_amount_val_->setText(QStringLiteral("%1 %").arg(int(std::lround(r.amount * 100.0))));
    refl_glass_->setChecked(r.glass);
    refl_falloff_->setValue(r.glass_falloff);
    refl_falloff_->setEnabled(r.glass);
    refl_view_->setCurrentIndex(r.view == "base" ? 1 : r.view == "specular" ? 2 : 0);
    refl_cx_->setValue(r.window.cx * 100.0), refl_cy_->setValue(r.window.cy * 100.0);
    refl_w_->setValue(r.window.w * 100.0), refl_h_->setValue(r.window.h * 100.0);
    refl_angle_->setValue(r.window.angle_deg), refl_feather_->setValue(r.window.feather * 100.0);
    for (QWidget* w : std::initializer_list<QWidget*>{refl_shape_, refl_amount_, refl_glass_, refl_view_, refl_cx_, refl_cy_,
                                                      refl_w_, refl_h_, refl_angle_, refl_feather_})
        w->setEnabled(r.enabled);
    refl_falloff_->setEnabled(r.enabled && r.glass);
    refl_syncing_ = false;
    QString s;
    if (!r.enabled) s = QStringLiteral("Off. Turn it on and Draw a window over the glass.");
    else if (use_model_) s = QStringLiteral("Reflection works on the analytic reconstruction; it is off while a model reconstructs.");
    else if (r.amount >= 1.0 && !r.glass && r.view == "picture") s = QStringLiteral("At 100 %: the picture is unchanged. Lower Reflection to dim it.");
    else s = QStringLiteral("Shown on the frame on screen and in every master and movie made from this shot.");
    refl_status_->setText(s);
}

void MainWindow::set_reflection_drawing(bool on) {
    if (on && session_.painted_band() >= 0) arm_mask(-1);   // one pointer mode at a time
    refl_drawing_ = on;
    refl_drag_from_.reset();
    if (refl_draw_ && refl_draw_->isChecked() != on) {
        refl_syncing_ = true;
        refl_draw_->setChecked(on);
        refl_syncing_ = false;
    }
#ifdef RUDRA_APP_VIEWER
    if (viewer_) viewer_->set_paint_mode(on || session_.painted_band() >= 0);
#endif
    if (on && !session_.grade.reflection.enabled) {
        ReflectionState r = session_.grade.reflection;
        r.enabled = true;
        session_.set_reflection(r);
    }
}

// A drag on the picture while Draw is on: the window spans from where it started to where the pointer is (frame
// pixels), kept upright; the shape, the angle and the edge stay as they were.
bool MainWindow::reflection_drag(double x0, double y0, double x1, double y1) {
    if (!refl_drawing_ || !current_frame_) return false;
    const double W = std::max(current_frame_->sdr.width(), 1), H = std::max(current_frame_->sdr.height(), 1);
    if (!refl_drag_from_) {
        refl_drag_from_ = QPointF(x0, y0);
        session_.reflection_press();
    }
    const QPointF a = *refl_drag_from_;
    ReflectionState r = session_.grade.reflection;
    r.enabled = true;
    r.window.cx = float((a.x() + x1) / 2.0 / W), r.window.cy = float((a.y() + y1) / 2.0 / H);
    r.window.w = float(std::max(std::abs(x1 - a.x()) / W, 0.005)), r.window.h = float(std::max(std::abs(y1 - a.y()) / H, 0.005));
    r.window.angle_deg = 0.0f;
    session_.reflection_input(r);
    return true;
}

bool MainWindow::reflection_drag_end() {
    if (!refl_drawing_) return false;
    const bool drew = refl_drag_from_.has_value();
    refl_drag_from_.reset();
    if (drew) set_reflection_drawing(false);   // one window per Draw
    return true;
}

MasterRequest MainWindow::with_reflection(MasterRequest q) const {
    const ReflectionState& r = session_.grade.reflection;
    q.reflection.enabled = r.enabled;
    q.reflection.window = r.window;
    q.reflection.amount = r.amount;
    q.reflection.glass = r.glass;
    q.reflection.glass_falloff = r.glass_falloff;
    q.reflection.view = r.view;
    q.reflection.source_bits = current_frame_ && current_frame_->header.source_bits ? std::clamp(*current_frame_->header.source_bits, 8, 16) : 8;
    q.reflection.seed = current_frame_ ? std::uint32_t(std::max(current_frame_->index, 0)) : 0u;
    return q;
}

// The frame on screen through the same grade_master the masters use, off the UI thread, when Reflection changes
// anything; otherwise the viewer's own picture (the frame set again if a reflection preview was showing).
void MainWindow::apply_reflection_view() {
#ifdef RUDRA_APP_VIEWER
    if (!viewer_ || !current_frame_) return;
    const bool route_ok = !use_model_ && !aces_routed() && !headroom_routed();
    MasterRequest q = master_request();
    const bool acts = route_ok && reflection_acts(q.reflection) && !playing();
    if (!acts) {
        if (refl_shown_) {
            refl_shown_ = false;
            const auto& cur = *current_frame_;
            viewer_->set_frame({cur.sdr, cur.fields, cur.scalars, cur.model});
            viewer_->set_composite(session_.composite_params());
            apply_fill_view(/*quiet=*/true);
        }
        return;
    }
    if (refl_running_) {
        refl_again_ = true;
        return;
    }
    refl_running_ = true;
    const int gen = ++refl_gen_;
    auto cur = current_frame_;
    QPointer<MainWindow> self(this);
    if (refl_worker_.joinable()) refl_worker_.join();
    refl_worker_ = std::thread([self, cur, q, gen] {
        std::shared_ptr<const NetworkLinearImage> img, base;
        std::vector<float> codes;
        if (auto g = grade_master(cur->sdr, cur->fields, cur->scalars, cur->model, q)) {
            NetworkLinearImage n(cur->sdr.height(), cur->sdr.width());
            auto out = n.buffer().span();
            const auto in = g->nits.span();
            for (std::size_t i = 0; i < out.size() && i < in.size(); ++i) out[i] = float(in[i] / 10000.0);
            img = std::make_shared<const NetworkLinearImage>(std::move(n));
            base = cur->baseline ? cur->baseline
                                 : std::make_shared<const NetworkLinearImage>(analytic_baseline(cur->sdr, cur->model.corpus_ev));
            const std::size_t px = std::size_t(cur->sdr.width()) * std::size_t(cur->sdr.height());
            codes.resize(px);
            for (std::size_t i = 0; i < px; ++i)
                codes[i] = std::max({cur->sdr.buffer().plane(0)[i], cur->sdr.buffer().plane(1)[i], cur->sdr.buffer().plane(2)[i]});
        }
        QMetaObject::invokeMethod(qApp, [self, cur, img, base, codes = std::move(codes), gen] {
            if (!self) return;
            self->refl_running_ = false;
            if (img && gen == self->refl_gen_ && self->viewer_ && self->current_frame_ && self->current_frame_->index == cur->index) {
                self->viewer_->set_composited(*img, *base, codes);
                self->viewer_->set_source_sdr(cur->sdr);
                self->refl_shown_ = true;
            }
            if (self->refl_again_) {
                self->refl_again_ = false;
                self->apply_reflection_view();
            }
        });
    });
#endif
}

}  // namespace rudra::app
