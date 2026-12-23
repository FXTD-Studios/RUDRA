// 1.5 (5 Dec 2026): Reflection in the app. A reflection on glass is dimmed inside a window the artist draws on the
// viewer (automatic detection missed its gate: configs/experiments/step24_reflection_detector_1_5.json). The split is
// core/reflection.hpp's, through deliver ReflectionRequest in grade_master, so the viewer, the masters, the movie
// export, Batch and the command line all make the same picture. Reflection at 100 %, no Glass and the Picture view are
// the master bit for bit: the viewer then shows its own GPU picture as before.
#include "main_window.hpp"
#include "theme.hpp"
#include "aces_engine.hpp"
#include "widgets.hpp"
#include "playback.hpp"
#include "rudra/core/corner_track.hpp"
#include "rudra/core/video_predict.hpp"
#include "rudra/media/sequence.hpp"
#include "rudra/media/still.hpp"
#include <QProgressDialog>
#include <QStatusBar>
#include <atomic>
#include <future>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QStackedWidget>
#include <QTimer>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "rudra/core/baseline.hpp"
#include "rudra/core/viewport.hpp"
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
    s->setMinimumWidth(56);   // 6 Dec: the card fits the inspector's width (it ran past it and clipped Draw)
    s->setMinimumHeight(32);  // and keeps the inspector's row height without its arrows
    return s;
}

// 6 Dec 2026: the Reflection window's outline over the picture. Frameless, see-through and transparent for input, so the
// drag that draws the window still reaches the viewer under it.
class ReflectionOverlay : public QWidget {
public:
    explicit ReflectionOverlay(QWidget* owner)
        : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus |
                             Qt::NoDropShadowWindowHint) {
        setObjectName("reflOverlay");
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
    }
    QRectF picture;          // the frame on screen, in this window's coordinates
    ReflectionWindow window;
    bool drawing = false;    // Draw is armed: a hint until the first drag
    // 10 Dec 2026: the outline as core fills it (any shape), the free shape's points, and a free shape being drawn
    std::vector<QPointF> outline, handles, pending, stroke;
    bool editing = false;
    QString hint;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        if (picture.isEmpty()) return;
        auto dashed = [&p](const QPainterPath& path) {
            p.setPen(QPen(QColor(0, 0, 0, 170), 3.0));      // a dark edge so the line shows on white glass too
            p.drawPath(path);
            QPen line(theme_colour(QStringLiteral("accent")), 1.6, Qt::DashLine);
            line.setDashPattern({6, 4});
            p.setPen(line);
            p.drawPath(path);
        };
        QRectF box;
        if (outline.size() >= 3) {
            QPainterPath path;
            path.addPolygon(QPolygonF(QList<QPointF>(outline.begin(), outline.end())));
            path.closeSubpath();
            dashed(path);
            box = path.boundingRect();
        }
        for (const QPointF& h : handles) {   // the free shape's points
            const QRectF r(h.x() - 4, h.y() - 4, 8, 8);
            p.setPen(QPen(QColor(0, 0, 0, 200), 1.0));
            p.setBrush(editing ? QColor(255, 255, 255) : theme_colour(QStringLiteral("accent")));
            p.drawRect(r);
        }
        if (!pending.empty() || stroke.size() > 1) {   // a free shape being drawn
            QPainterPath path;
            const auto& line = stroke.size() > 1 ? stroke : pending;
            path.moveTo(line.front());
            for (std::size_t k = 1; k < line.size(); ++k) path.lineTo(line[k]);
            dashed(path);
            p.setBrush(theme_colour(QStringLiteral("playhead")));
            for (std::size_t k = 0; k < pending.size(); ++k) {
                const double r = k == 0 && pending.size() >= 3 ? 6.0 : 4.0;   // the first point closes the shape
                p.setPen(QPen(QColor(0, 0, 0, 200), 1.0));
                p.drawEllipse(pending[k], r, r);
            }
            if (box.isNull()) box = path.boundingRect();
        }
        const QString tag = !hint.isEmpty() ? hint : drawing ? QStringLiteral("Drag over the glass") : QStringLiteral("Reflection");
        QFont f = font();
        f.setPointSizeF(9.5);
        f.setBold(true);
        p.setFont(f);
        const QPointF top = box.isNull() ? picture.center() : QPointF(box.center().x(), box.top());
        const QRectF t(top.x() - 160, top.y() - 24, 320, 18);
        p.setPen(QColor(0, 0, 0, 200));
        p.drawText(t.translated(1, 1), Qt::AlignCenter, tag);
        p.setPen(theme_colour(QStringLiteral("accent")));
        p.drawText(t, Qt::AlignCenter, tag);
    }
};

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
    into->addLayout(top);
    // 6 Dec: shape and Draw on their own row, so the card is no wider than the inspector
    auto* shapeHeading = new QLabel(tr("Mask"),parent);
    shapeHeading->setProperty("studioSection",true);
    shapeHeading->hide();
    into->addWidget(shapeHeading);
    auto* shape_row = new QHBoxLayout();
    refl_shape_ = new QComboBox(parent);
    refl_shape_->setObjectName("reflShape");
    refl_shape_->addItem("Ellipse", "ellipse");
    refl_shape_->addItem("Rectangle", "rectangle");
    refl_shape_->addItem("Free", "free");   // 10 Dec 2026: a shape of any outline, its points keyed
    refl_shape_->setMinimumWidth(80);
    shape_row->addWidget(refl_shape_, 1);
    refl_draw_ = new QPushButton("Draw", parent);
    refl_draw_->setObjectName("reflDraw");
    refl_draw_->setCheckable(true);
    refl_draw_->setToolTip("Drag on the picture from one corner of the glass to the other. Free: click point by point "
                           "(click the first point to close) or drag freehand round the glass");
    shape_row->addWidget(refl_draw_);
    into->addLayout(shape_row);
    // 10 Dec 2026: a free shape's own row: its curve and Edit points (drag a point; click an edge to add one; Alt-click a
    // point to take it away; drag inside to move the whole shape).
    refl_free_row_ = new QWidget(parent);
    refl_free_row_->setObjectName("reflFreeRow");
    auto* free_row = new QHBoxLayout(refl_free_row_);
    free_row->setContentsMargins(0, 0, 0, 0);
    refl_smooth_ = new QCheckBox("Smooth curve", refl_free_row_);
    refl_smooth_->setObjectName("reflSmooth");
    refl_smooth_->setToolTip("A smooth curve through the points; off: straight edges between them");
    free_row->addWidget(refl_smooth_, 1);
    refl_edit_ = new QPushButton("Edit points", refl_free_row_);
    refl_edit_->setObjectName("reflEdit");
    refl_edit_->setCheckable(true);
    refl_edit_->setToolTip("On the picture: drag a point to move it, click an edge to add a point, Alt-click a point to "
                           "take it away, drag inside the shape to move it all");
    free_row->addWidget(refl_edit_);
    into->addWidget(refl_free_row_);

    refl_full_ = new QCheckBox(tr("Full reflection removal"), parent);
    refl_full_->setObjectName("reflFullRemoval");
    refl_full_->setToolTip(tr("Experimental. Draw tightly around the glare. Sequential renders can recover detail "
                              "from earlier frames. AI Fill can invent missing detail on analytic EXR masters."));
    auto* mixHeading = new QLabel(tr("Separation"),parent);
    mixHeading->setProperty("studioSection",true);
    mixHeading->hide();
    into->addWidget(mixHeading);
    into->addWidget(refl_full_);
    auto* amt = new QHBoxLayout();
    auto* al = new QLabel("Reflection", parent);
    al->setObjectName("reflAmountLabel");
    amt->addWidget(al);
    refl_amount_ = new QSlider(Qt::Horizontal, parent);
    refl_amount_->setObjectName("reflAmount");
    refl_amount_->setRange(0, 100);
    refl_amount_->setToolTip("100 % keeps the original picture. 0 % applies maximum suppression.");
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
    refl_falloff_ = spin(parent, "reflFalloff", 0.0, 6.0, 0.5, 1, " st", "Stops of reflection lost per stop of exposure (st per st)");
    refl_falloff_->setButtonSymbols(QAbstractSpinBox::NoButtons);
    refl_falloff_->setMinimumWidth(60);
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
    refl_view_->setMinimumWidth(80);
    show->addWidget(refl_view_, 1);
    into->addLayout(show);

    auto* transformHeading = new QLabel(tr("Transform"),parent);
    transformHeading->setProperty("studioSection",true);
    transformHeading->hide();
    into->addWidget(transformHeading);
    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(8);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);
    refl_cx_ = spin(parent, "reflCx", -50.0, 150.0, 1.0, 1, " %", "Centre across the picture");
    refl_cy_ = spin(parent, "reflCy", -50.0, 150.0, 1.0, 1, " %", "Centre down the picture");
    refl_w_ = spin(parent, "reflW", 0.5, 200.0, 1.0, 1, " %", "Width, a share of the picture's width");
    refl_h_ = spin(parent, "reflH", 0.5, 200.0, 1.0, 1, " %", "Height, a share of the picture's height");
    refl_angle_ = spin(parent, "reflAngle", -180.0, 180.0, 1.0, 0, QStringLiteral("°"), "Rotation, clockwise");
    refl_feather_ = spin(parent, "reflFeather", -50.0, 50.0, 0.5, 1, " %",
                         "Soft edge, a share of the picture's height: above 0 it fades outward from the outline, below 0 "
                         "inward (the outline is the outer edge), 0 a hard edge");
    const std::pair<const char*, QDoubleSpinBox*> cells[] = {{"X", refl_cx_}, {"Y", refl_cy_}, {"W", refl_w_},
                                                             {"H", refl_h_}, {"Angle", refl_angle_}, {"Edge", refl_feather_}};
    for (int i = 0; i < 6; ++i) {
        cells[i].second->setButtonSymbols(QAbstractSpinBox::NoButtons);   // room for "50.0 %" (type, scroll or drag)
        grid->addWidget(new QLabel(cells[i].first, parent), i / 2, (i % 2) * 2);
        grid->addWidget(cells[i].second, i / 2, (i % 2) * 2 + 1);
    }
    into->addLayout(grid);
    // 1.5 (10 Dec 2026): keys, so the window can follow glass that moves. Key adds one at the frame on screen (or takes
    // that one away); once the shot has keys, a change to the window or Reflection on any frame is a key there.
    auto* motionHeading = new QLabel(tr("Tracking"),parent);
    motionHeading->setProperty("studioSection",true);
    motionHeading->hide();
    into->addWidget(motionHeading);
    auto* keys = new QHBoxLayout();
    refl_key_ = new QPushButton(QStringLiteral("Add key"), parent);
    refl_key_->setObjectName("reflKey");
    refl_key_->setToolTip("Keep the window and Reflection as they are on this frame. Between keys the window moves in a "
                          "straight line; once there is a key, any change you make on another frame adds one there");
    refl_prev_key_ = new QPushButton(QStringLiteral("\u2039"), parent);
    refl_prev_key_->setObjectName("reflPrevKey");
    refl_prev_key_->setToolTip("Go to the key before this frame");
    refl_next_key_ = new QPushButton(QStringLiteral("\u203A"), parent);
    refl_next_key_->setObjectName("reflNextKey");
    refl_next_key_->setToolTip("Go to the key after this frame");
    for (QPushButton* b : {refl_prev_key_, refl_next_key_}) b->setFixedWidth(30);
    keys->setSpacing(6);
    refl_clear_keys_ = new QPushButton(QStringLiteral("Clear"), parent);
    refl_clear_keys_->setObjectName("reflClearKeys");
    refl_clear_keys_->setToolTip("Take away every key: the window and Reflection on this frame stay, for the whole shot");
    keys->addWidget(refl_prev_key_);
    keys->addWidget(refl_key_, 1);
    keys->addWidget(refl_next_key_);
    keys->addWidget(refl_clear_keys_);
    into->addLayout(keys);
    refl_autokey_ = new QCheckBox("Autokey", parent);   // 10 Dec 2026, as in Nuke
    refl_autokey_->setObjectName("reflAutokey");
    refl_autokey_->setToolTip("On: any change to the window, its points or Reflection keys the frame on screen. Off: a "
                              "change on a key frame edits that key; between keys it moves every key by the same amount");
    refl_autokey_->setChecked(QSettings().value("reflection/autokey", true).toBool());
    auto* tracking = new QHBoxLayout();
    tracking->addWidget(refl_autokey_, 1);
    refl_track_back_ = new QPushButton(QStringLiteral("\u2039 Track"), parent);
    refl_track_forward_ = new QPushButton(QStringLiteral("Track \u203a"), parent);
    refl_track_back_->setObjectName("reflTrackBack");
    refl_track_forward_->setObjectName("reflTrackForward");
    for (auto* button : {refl_track_back_, refl_track_forward_}) {
        tracking->addWidget(button);
        const int direction = button == refl_track_back_ ? -1 : 1;
        button->setToolTip(tr("Follow texture inside this window %1 until the next key, range boundary or weak match. "
                              "Review the keys after tracking. Undo removes the whole pass.")
                               .arg(direction < 0 ? tr("backward") : tr("forward")));
        connect(button, &QPushButton::clicked, this, [this, direction] { track_reflection(direction); });
    }
    into->addLayout(tracking);
    connect(refl_autokey_, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue("reflection/autokey", on);
        sync_reflection_card();
    });
    refl_keys_note_ = new QLabel(parent);
    refl_keys_note_->setObjectName("reflKeysNote");
    refl_keys_note_->setProperty("role", "note");
    refl_keys_note_->setWordWrap(true);
    into->addWidget(refl_keys_note_);
    connect(refl_key_, &QPushButton::clicked, this, [this] { reflection_toggle_key(); });
    connect(refl_clear_keys_, &QPushButton::clicked, this, [this] { reflection_clear_keys(); });
    auto go_key = [this](bool forward) {
        const auto& ks = session_.grade.reflection.keys;
        const int here = reflection_key_frame();
        int to = -1;
        if (forward) {
            for (const auto& k : ks)
                if (k.frame > here) { to = k.frame; break; }
        } else {
            for (auto it = ks.rbegin(); it != ks.rend(); ++it)
                if (it->frame < here) { to = it->frame; break; }
        }
        if (to >= 0) step_to(to);
    };
    connect(refl_prev_key_, &QPushButton::clicked, this, [go_key] { go_key(false); });
    connect(refl_next_key_, &QPushButton::clicked, this, [go_key] { go_key(true); });
    refl_status_ = new QLabel(parent);
    refl_status_->setObjectName("reflStatus");
    refl_status_->setProperty("role", "note");
    refl_status_->setWordWrap(true);
    into->addWidget(refl_status_);
    refl_route_ = new QPushButton(parent);
    refl_route_->setObjectName("reflRoute");
    refl_route_->setToolTip("The viewer shows the learned ACES 2.0 model's picture while the model is loaded; Reflection "
                            "works on the analytic picture. This switches what the viewer shows (Deliver is unchanged)");
    refl_route_->hide();
    connect(refl_route_, &QPushButton::clicked, this, [this] {
        const bool to_analytic = aces_routed();
        set_aces_viewer(!to_analytic);
        log(to_analytic ? QStringLiteral("Reflection: the viewer shows the analytic picture (the learned ACES 2.0 picture: the button again)")
                        : QStringLiteral("Reflection: the viewer shows the learned ACES 2.0 picture again"));
        sync_reflection_card();
    });
    into->addWidget(refl_route_);

    // Each control writes its own field only: one undo step per change (a slider: one per drag). 1.5 row 59: every control
    // wrote the whole state back from the card, so a change to Reflection put the number boxes' rounding (0.1 %) into a
    // drawn window.
    using Set = std::function<void(ReflectionState&)>;
    auto commit = [this](bool undo_step, const Set& set) {
        if (refl_syncing_) return;
        ReflectionState r = session_.grade.reflection;
        set(r);
        if (undo_step) session_.set_reflection(r);
        else session_.reflection_input(r);
    };
    connect(refl_on_, &QCheckBox::toggled, this, [commit](bool on) { commit(true, [on](ReflectionState& r) { r.enabled = on; }); });
    connect(refl_shape_, &QComboBox::currentIndexChanged, this, [this, commit] {
        const QString kind = refl_shape_->currentData().toString();
        // 10 Dec 2026: Free starts from the shape that was there (its points in every key); the others leave it.
        commit(true, [kind](ReflectionState& r) {
            const bool was_free = r.window.free;
            if (kind == "free") {
                if (!was_free || r.window.points.size() < 3) {
                    const auto pts = reflection_points_like(r.window);
                    r.window.points = pts;
                    for (auto& k : r.keys) k.window.points = pts;
                }
                r.window.free = true;
                r.window.ellipse = false;   // the points above came from the shape that was there
            } else {
                r.window.free = false;
                r.window.ellipse = kind == "ellipse";
            }
        });
        if (kind != "free" && refl_editing_) set_reflection_editing(false);
    });
    connect(refl_smooth_, &QCheckBox::toggled, this, [commit](bool on) { commit(true, [on](ReflectionState& r) { r.window.smooth = on; }); });
    connect(refl_edit_, &QPushButton::toggled, this, [this](bool on) {
        if (!refl_syncing_) set_reflection_editing(on);
    });
    connect(refl_full_, &QCheckBox::toggled, this, [commit](bool on) {
        commit(true, [on](ReflectionState& r) {
            r.full_removal = on;
            // A new window (including a track with no authored dimming)
            // starts at full strength. Preserve existing amount animation.
            if (on && r.amount == 1.0 && std::all_of(r.keys.begin(), r.keys.end(),
                    [](const ReflectionKey& k) { return k.amount == 1.0; })) {
                r.amount = 0.0;
                for (auto& key : r.keys) key.amount = 0.0;
            }
        });
    });
    connect(refl_glass_, &QCheckBox::toggled, this, [commit](bool on) { commit(true, [on](ReflectionState& r) { r.glass = on; }); });
    connect(refl_view_, &QComboBox::currentIndexChanged, this, [this, commit] {
        const std::string view = refl_view_->currentData().toString().toStdString();
        commit(true, [view](ReflectionState& r) { r.view = view; });
    });
    connect(refl_falloff_, &QDoubleSpinBox::valueChanged, this, [commit](double v) {
        commit(true, [v](ReflectionState& r) { r.glass_falloff = v; });
    });
    // The window and Reflection: on this frame (its key when the shot has keys; 1.5, 10 Dec 2026).
    using Edit = std::function<void(ReflectionWindow&, double)>;
    const std::pair<QDoubleSpinBox*, Edit> fields[] = {
        {refl_cx_, [](ReflectionWindow& w, double v) { w.cx = float(v / 100.0); }},
        {refl_cy_, [](ReflectionWindow& w, double v) { w.cy = float(v / 100.0); }},
        {refl_w_, [](ReflectionWindow& w, double v) { w.w = float(v / 100.0); }},
        {refl_h_, [](ReflectionWindow& w, double v) { w.h = float(v / 100.0); }},
        {refl_angle_, [](ReflectionWindow& w, double v) { w.angle_deg = float(v); }},
        {refl_feather_, [](ReflectionWindow& w, double v) { w.feather = float(v / 100.0); }}};
    for (const auto& [box, field] : fields)
        connect(box, &QDoubleSpinBox::valueChanged, this, [this, field](double v) {
            if (refl_syncing_) return;
            edit_reflection_here(true, [&field, v](ReflectionWindow& w, double&) { field(w, v); });
        });
    connect(refl_amount_, &QSlider::sliderPressed, this, [this] { session_.reflection_press(); });
    connect(refl_amount_, &QSlider::valueChanged, this, [this](int v) {
        refl_amount_val_->setText(QStringLiteral("%1 %").arg(v));
        if (refl_syncing_) return;
        // a key or a click on the track: a step of its own
        edit_reflection_here(!refl_amount_->isSliderDown(), [v](ReflectionWindow&, double& amount) { amount = v / 100.0; });
    });
    connect(refl_draw_, &QPushButton::toggled, this, [this](bool on) { set_reflection_drawing(on); });
    sync_reflection_card();
}

void MainWindow::sync_reflection_card() {
    if (!refl_card_) return;
    const ReflectionState r = reflection_here();   // 1.5 (10 Dec 2026): the keys' window and amount on this frame
    refl_syncing_ = true;
    refl_on_->setChecked(r.enabled);
    refl_shape_->setCurrentIndex(r.window.free ? 2 : r.window.ellipse ? 0 : 1);
    refl_smooth_->setChecked(r.window.smooth);
    refl_free_row_->setVisible(r.window.free);
    refl_edit_->setChecked(refl_editing_);
    refl_smooth_->setEnabled(r.enabled);
    refl_edit_->setEnabled(r.enabled);
    if (!refl_amount_->isSliderDown()) refl_amount_->setValue(int(std::lround(r.amount * 100.0)));
    refl_amount_val_->setText(QStringLiteral("%1 %").arg(int(std::lround(r.amount * 100.0))));
    refl_full_->setChecked(r.full_removal);
    refl_full_->setEnabled(r.enabled);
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
    // Keys (1.5, 10 Dec 2026)
    const bool usable = r.enabled && reflection_keys_usable();
    const int here = reflection_key_frame();
    const bool on_key = std::any_of(r.keys.begin(), r.keys.end(), [here](const ReflectionKey& k) { return k.frame == here; });
    refl_key_->setText(on_key ? QStringLiteral("Remove key") : QStringLiteral("Add key"));
    refl_key_->setEnabled(usable);
    refl_prev_key_->setEnabled(usable && !r.keys.empty() && r.keys.front().frame < here);
    refl_next_key_->setEnabled(usable && !r.keys.empty() && r.keys.back().frame > here);
    refl_clear_keys_->setEnabled(r.enabled && !r.keys.empty());
    refl_autokey_->setEnabled(usable);
#ifdef RUDRA_HAVE_STILL_DECODE
    const bool trackable = usable && !use_model_ && !aces_routed() && !headroom_routed();
#else
    constexpr bool trackable = false;
#endif
    refl_track_back_->setEnabled(trackable && here > 0);
    refl_track_forward_->setEnabled(trackable && here + 1 < int(frames_.size()));
    if (!reflection_keys_usable()) refl_keys_note_->setText(QStringLiteral("Keys are for a shot of more than one frame."));
    else if (r.keys.empty())
        refl_keys_note_->setText(QStringLiteral("No keys: one window for the whole shot. Add key to make the window follow the glass."));
    else {
        QStringList at;
        for (const auto& k : r.keys) {
            if (at.size() == 8 && r.keys.size() > 10) {
                at << QStringLiteral("\u2026") << QString::number(r.keys.back().frame + 1);
                break;
            }
            at << QString::number(k.frame + 1);
        }
        refl_keys_note_->setText(QStringLiteral("%1 key%2, at frame%2 %3. %4")
                                     .arg(int(r.keys.size()))
                                     .arg(r.keys.size() == 1 ? QString() : QStringLiteral("s"))
                                     .arg(at.join(QStringLiteral(", ")))
                                     .arg(on_key ? QStringLiteral("This frame is a key.")
                                          : reflection_autokey() ? QStringLiteral("A change here adds a key here.")
                                                                 : QStringLiteral("Autokey is off: a change here moves every key.")));
    }
    if (scrub_) {
        std::vector<int> frames;
        if (r.enabled)
            for (const auto& k : r.keys) frames.push_back(k.frame);
        scrub_->set_keys(std::move(frames));
    }
    refl_syncing_ = false;
    QString s;
    // 1.5 row 59: Glass changes nothing at Exposure 0 or above, so at 100 % the picture is unchanged then too
    const bool unchanged = r.amount >= 1.0 && (!r.glass || session_.grade.exposure_ev >= 0.0) && r.view == "picture";
    if (refl_drawing_ && r.window.free)
        s = QStringLiteral("Click round the glass point by point and click the first point to close, or drag freehand round it "
                           "(Draw again to stop: 3 points or more make the shape).");
    else if (refl_drawing_) s = QStringLiteral("Drag across the glass to draw the window (Draw again to stop).");
    else if (refl_editing_)
        s = QStringLiteral("Drag a point to move it, click an edge to add one, Alt-click a point to take it away, drag inside "
                           "to move the shape (Edit points again to stop).");
    else if (!r.enabled) s = QStringLiteral("Off. Turn it on and Draw a window over the glass.");
    else if (use_model_) s = QStringLiteral("Reflection works on the analytic reconstruction; it is off while a model reconstructs.");
    else if (aces_routed())
        s = QStringLiteral("The viewer shows the learned ACES 2.0 picture, and Reflection works on the analytic one: you can "
                           "draw the window here, and see its effect after switching below.");
    else if (headroom_routed()) s = QStringLiteral("Reflection works on the analytic picture; it is off while Keep super-whites shows it.");
    else if (unchanged)
        s = r.glass ? QStringLiteral("At 100 % and Exposure 0 or above: the picture is unchanged. Lower Reflection or Exposure to dim it.")
                    : QStringLiteral("At 100 %: the picture is unchanged. Lower Reflection to dim it.");
    else if (r.full_removal)
        s = tr("Experimental. 0% removes most. Paused view uses one frame. Sequential renders also use earlier frames. "
               "AI Fill on analytic EXRs generates missing detail.");
    else s = QStringLiteral("Shown on the frame on screen and in every master and movie made from this shot.");
    refl_status_->setText(s);
    if (refl_route_) {
        const bool engine_ready = aces_engine_ && aces_engine_->state() == AcesEngine::State::Ready && !frames_.empty();
        refl_route_->setText(aces_routed() ? QStringLiteral("Show the analytic picture") : QStringLiteral("Back to the learned ACES picture"));
        // 10 Dec 2026: also whenever the viewer was switched away from the loaded model, so the way back is never hidden
        refl_route_->setVisible(engine_ready && (aces_routed() || r.enabled || !aces_view_));
    }
    place_reflection_overlay();
}

// The outline follows the window's settings, the picture's zoom and pan, and the main window; shown while the window
// is on and the picture is on screen. A light poll catches zoom and pan, which the viewer does not announce.
void MainWindow::place_reflection_overlay() {
#ifdef RUDRA_APP_VIEWER
    const ReflectionState r = reflection_here();   // 1.5 (10 Dec 2026): where the keys put the window on this frame
    QWidget* host = findChild<QWidget*>("viewerHost");
    const QSize fs = reflection_frame_size();
    // 10 Dec: also while a shape is being drawn (its points show even with Reflection off)
    const bool show = (r.enabled || refl_drawing_) && viewer_ && host && !fs.isEmpty() && isVisible() && !isMinimized() && host->isVisible() &&
                      viewer_stack_ && viewer_stack_->currentWidget() == host && body_stack_ && body_stack_->currentIndex() == 0;
    if (!show) {
        if (refl_overlay_) refl_overlay_->hide();
        if (refl_overlay_timer_) refl_overlay_timer_->stop();
        return;
    }
    if (!refl_overlay_) {
        refl_overlay_ = new ReflectionOverlay(this);
        refl_overlay_timer_ = new QTimer(this);
        refl_overlay_timer_->setInterval(120);
        connect(refl_overlay_timer_, &QTimer::timeout, this, [this] { place_reflection_overlay(); });
    }
    auto* o = static_cast<ReflectionOverlay*>(refl_overlay_);
    const QRect g(host->mapToGlobal(QPoint(0, 0)), host->size());
    const PlacedRect pr = place(viewer_->viewport(), ViewSize{double(host->width()), double(host->height())},
                                ViewSize{double(fs.width()), double(fs.height())});
    const QRectF pic(pr.left, pr.top, pr.width, pr.height);
    // 10 Dec 2026: frame pixels to the overlay's own coordinates; the outline is core's, so what is drawn is what fills
    const double sx = pic.width() / fs.width(), sy = pic.height() / fs.height();
    auto screen = [&](double x, double y) { return QPointF(pic.left() + x * sx, pic.top() + y * sy); };
    std::vector<QPointF> outline, handles, pending, stroke;
    for (const auto& q : reflection_window_outline(r.window, fs.width(), fs.height())) outline.push_back(screen(q[0], q[1]));
    if (r.window.free && (refl_editing_ || refl_drawing_ || refl_edit_point_ >= 0))
        for (std::size_t i = 0; i < r.window.points.size(); ++i) {
            const auto q = reflection_point_px(r.window, i, fs.width(), fs.height());
            handles.push_back(screen(q[0], q[1]));
        }
    for (const QPointF& q : refl_pending_) pending.push_back(screen(q.x(), q.y()));
    for (const QPointF& q : refl_stroke_) stroke.push_back(screen(q.x(), q.y()));
    if (refl_drawing_ && r.window.free && (!refl_pending_.empty() || !refl_stroke_.empty())) outline.clear();   // the new one
    const QString hint = refl_editing_ ? QStringLiteral("Edit points")
                         : refl_drawing_ && r.window.free
                             ? (refl_pending_.size() >= 3 ? QStringLiteral("Click the first point to close")
                                                          : QStringLiteral("Click point by point, or drag round the glass"))
                             : QString();
    const bool moved = o->geometry() != g || o->picture != pic || !(o->window == r.window) || o->drawing != refl_drawing_ ||
                       o->outline != outline || o->handles != handles || o->pending != pending || o->stroke != stroke ||
                       o->editing != refl_editing_ || o->hint != hint;
    if (o->geometry() != g) o->setGeometry(g);
    o->picture = pic, o->window = r.window, o->drawing = refl_drawing_;
    o->outline = std::move(outline), o->handles = std::move(handles), o->pending = std::move(pending), o->stroke = std::move(stroke);
    o->editing = refl_editing_, o->hint = hint;
    if (!o->isVisible()) o->show();
    if (moved) o->update();
    o->raise();
    if (!refl_overlay_timer_->isActive()) refl_overlay_timer_->start();
#endif
}

void MainWindow::set_reflection_drawing(bool on) {
    if (on) {   // one pointer mode at a time (1.5 row 59: Calibrate and the region and clip-peak picks too, not only the brush)
        if (session_.painted_band() >= 0) arm_mask(-1);
        arm_calibration(-1);
        if (region_pick_armed_) arm_region_pick(false);
        if (clip_pick_armed_) arm_clip_peak(false);
        if (refl_editing_) set_reflection_editing(false);   // 10 Dec 2026: Draw and Edit points, one at a time
    } else if (!refl_drawing_ && !refl_drag_from_) {
        if (refl_editing_) set_reflection_editing(false);   // 10 Dec 2026: the other modes end Edit points too
        return;   // already off: nothing to put back (the other modes call this when they arm)
    }
    if (!on && refl_drawing_ && refl_pending_.size() >= 3) {   // 10 Dec 2026: Draw again closes a free shape of 3+ points
        const std::vector<QPointF> pts = refl_pending_;
        refl_pending_.clear();
        reflection_commit_free(pts);
    }
    refl_pending_.clear();
    refl_stroke_.clear();
#ifdef RUDRA_APP_VIEWER
    // 6 Dec 2026 (Ahmed: Draw does nothing): the drag has to land on the picture itself. A Before | After or scan page
    // in front of it takes the drag instead, so Draw brings the picture forward, and says in the log what it saw.
    if (on) {
        QWidget* host = findChild<QWidget*>("viewerHost");
        const QWidget* page = viewer_stack_ ? viewer_stack_->currentWidget() : nullptr;
        log(QStringLiteral("Reflection Draw: viewer %1, frame %2, route %5, page %3%4")
                .arg(viewer_ ? "yes" : "no", reflection_frame_size().isEmpty() ? "no" : "yes",
                     page ? page->objectName() : QStringLiteral("none"),
                     host && page != host ? QStringLiteral(" (bringing the picture forward)") : QString(),
                     aces_routed() ? QStringLiteral("learned ACES") : headroom_routed() ? QStringLiteral("super-whites")
                                                                        : QStringLiteral("analytic")));
        if (host && viewer_stack_ && page != host) viewer_stack_->setCurrentWidget(host);
    }
#endif
    refl_drawing_ = on;
    refl_drag_from_.reset();
    refl_drag_moved_ = false;
    if (refl_draw_ && refl_draw_->isChecked() != on) {
        refl_syncing_ = true;
        refl_draw_->setChecked(on);
        refl_syncing_ = false;
    }
#ifdef RUDRA_APP_VIEWER
    if (viewer_) viewer_->set_paint_mode(on || session_.painted_band() >= 0);
#endif
    // 1.5 row 59: Draw no longer turns Reflection on by itself (an undo step of its own before the drag's): the drag
    // does, in its one undo step. The card says what to do meanwhile.
    if (!on) apply_reflection_view();   // the drag is over: the frame through the new window (skipped while dragging)
    sync_reflection_card();
}

// A drag on the picture while Draw is on: the window spans from where it started to where the pointer is (frame
// pixels), kept upright; the shape, the angle and the edge stay as they were.
QSize MainWindow::reflection_frame_size() const {
    if (current_frame_) return {current_frame_->sdr.width(), current_frame_->sdr.height()};
    if (aces_sdr_img_) return {aces_sdr_img_->width(), aces_sdr_img_->height()};
    if (shot_video_ && shot_video_->stream) return {shot_video_->stream->width, shot_video_->stream->height};
    return {};
}

std::optional<ReflectionWindow> reflection_drawn_window(QPointF from, QPointF to, QSize frame, const ReflectionWindow& old) {
    if (frame.isEmpty()) return std::nullopt;
    const double W = std::max(frame.width(), 1), H = std::max(frame.height(), 1);
    const double click = std::max(3.0, 0.005 * std::max(W, H));
    if (std::hypot(to.x() - from.x(), to.y() - from.y()) < click) return std::nullopt;
    ReflectionWindow w = old;
    w.cx = float((from.x() + to.x()) / 2.0 / W), w.cy = float((from.y() + to.y()) / 2.0 / H);
    w.w = float(std::max(std::abs(to.x() - from.x()) / W, 0.005)), w.h = float(std::max(std::abs(to.y() - from.y()) / H, 0.005));
    w.angle_deg = 0.0f;
    return w;
}

bool MainWindow::reflection_drag(double x0, double y0, double x1, double y1, bool alt) {
    const QSize fs = reflection_frame_size();   // 6 Dec: any route (on the learned ACES route there is no legacy frame)
    if ((!refl_drawing_ && !refl_editing_) || fs.isEmpty()) return false;
    const double W = fs.width(), H = fs.height();
    const double tol = std::max(1.0, 9.0 * reflection_px_per_screen());   // a handle's reach: 9 screen pixels
    // ---- 10 Dec 2026: Edit points on a free shape
    if (refl_editing_) {
        const ReflectionState here = reflection_here();
        if (!here.window.free) return true;
        if (!refl_drag_from_) {   // the press: what it lands on
            refl_drag_from_ = QPointF(x0, y0);
            refl_drag_moved_ = false;
            refl_edit_point_ = -1;
            refl_edit_shape_ = false;
            refl_edit_last_ = QPointF(x0, y0);
            const std::size_t n = here.window.points.size();
            int best = -1;
            double bd = tol;
            for (std::size_t i = 0; i < n; ++i) {
                const auto q = reflection_point_px(here.window, i, fs.width(), fs.height());
                const double d = std::hypot(q[0] - x0, q[1] - y0);
                if (d <= bd) bd = d, best = int(i);
            }
            if (best >= 0 && alt) {   // Alt-click: the point goes, in every key (3 stay at least)
                if (n > 3) {
                    reflection_points_all([best](std::vector<std::array<float, 2>>& p) {
                        if (std::size_t(best) < p.size() && p.size() > 3) p.erase(p.begin() + best);
                    });
                    log(QStringLiteral("Reflection: point %1 taken away").arg(best + 1));
                }
                return true;
            }
            if (best >= 0) {
                refl_edit_point_ = best;
                return true;
            }
            // an edge between two points: a point added there (in every key, at the same place along that edge)
            int seg = -1;
            double st = 0.0, sd = tol;
            for (std::size_t i = 0; i < n; ++i) {
                const auto a = reflection_point_px(here.window, i, fs.width(), fs.height());
                const auto b = reflection_point_px(here.window, (i + 1) % n, fs.width(), fs.height());
                const double vx = b[0] - a[0], vy = b[1] - a[1], L2 = vx * vx + vy * vy;
                const double t = L2 > 1e-12 ? std::clamp(((x0 - a[0]) * vx + (y0 - a[1]) * vy) / L2, 0.0, 1.0) : 0.0;
                const double d = std::hypot(a[0] + t * vx - x0, a[1] + t * vy - y0);
                if (d <= sd) sd = d, seg = int(i), st = t;
            }
            if (seg >= 0) {
                reflection_points_all([seg, st](std::vector<std::array<float, 2>>& p) {
                    const std::size_t m = p.size();
                    if (std::size_t(seg) >= m) return;
                    const auto& a = p[std::size_t(seg)];
                    const auto& b = p[(std::size_t(seg) + 1) % m];
                    p.insert(p.begin() + seg + 1, {float(a[0] + (b[0] - a[0]) * st), float(a[1] + (b[1] - a[1]) * st)});
                });
                refl_edit_point_ = seg + 1;
                refl_drag_moved_ = true;   // the insert was the undo step: the drag that follows is part of it
                return true;
            }
            // inside the shape: the whole shape moves
            const auto weights_here = reflection_window_outline(here.window, fs.width(), fs.height());
            bool inside = false;
            for (std::size_t i = 0, k = weights_here.size() - 1; i < weights_here.size(); k = i++) {
                const auto& a = weights_here[i];
                const auto& b = weights_here[k];
                if ((a[1] > y0) != (b[1] > y0) && x0 < (b[0] - a[0]) * (y0 - a[1]) / (b[1] - a[1]) + a[0]) inside = !inside;
            }
            refl_edit_shape_ = inside;
            return true;
        }
        if (refl_edit_point_ < 0 && !refl_edit_shape_) return true;
        if (!refl_drag_moved_) {
            if (std::hypot(x1 - refl_drag_from_->x(), y1 - refl_drag_from_->y()) < 0.5) return true;
            refl_drag_moved_ = true;
            session_.reflection_press();   // the drag is one undo step
        }
        const int idx = refl_edit_point_;
        const double dx = x1 - refl_edit_last_.x(), dy = y1 - refl_edit_last_.y();
        refl_edit_last_ = QPointF(x1, y1);
        const int fw = fs.width(), fh = fs.height();
        if (idx >= 0)
            edit_reflection_here(false, [idx, x1, y1, fw, fh](ReflectionWindow& w, double&) {
                reflection_set_point_px(w, std::size_t(idx), x1, y1, fw, fh);
            });
        else
            edit_reflection_here(false, [dx, dy, W, H](ReflectionWindow& w, double&) {
                w.cx = float(std::clamp(double(w.cx) + dx / W, -0.5, 1.5));
                w.cy = float(std::clamp(double(w.cy) + dy / H, -0.5, 1.5));
            });
        return true;
    }
    // ---- 10 Dec 2026: drawing a free shape: clicks add points, a drag draws freehand
    if (reflection_here().window.free) {
        if (!refl_drag_from_) {
            refl_drag_from_ = QPointF(x0, y0);
            refl_drag_moved_ = false;
            refl_stroke_ = {QPointF(x0, y0)};
            place_reflection_overlay();
            return true;
        }
        const QPointF to(x1, y1);
        if (std::hypot(to.x() - refl_stroke_.back().x(), to.y() - refl_stroke_.back().y()) >= std::max(1.0, 0.5 * tol / 9.0 * 3.0))
            refl_stroke_.push_back(to);
        if (!refl_drag_moved_ && std::hypot(to.x() - refl_drag_from_->x(), to.y() - refl_drag_from_->y()) >= tol) refl_drag_moved_ = true;
        place_reflection_overlay();
        return true;
    }
    if (!refl_drag_from_) {
        refl_drag_from_ = QPointF(x0, y0);
        refl_drag_moved_ = false;
        log(QStringLiteral("Reflection Draw: drag started at %1, %2 (frame pixels)").arg(x0, 0, 'f', 0).arg(y0, 0, 'f', 0));
    }
    // 1.5 row 59: a click (the press's own dot) drew a window of 0.5 % and replaced the one there; now the window
    // changes once the pointer has moved, and the whole draw, Reflection turned on with it, is one undo step.
    const auto drawn = reflection_drawn_window(*refl_drag_from_, QPointF(x1, y1), fs, reflection_here().window);
    if (!drawn && !refl_drag_moved_) return true;
    if (!refl_drag_moved_) {
        refl_drag_moved_ = true;
        session_.reflection_press();
    }
    if (!session_.grade.reflection.enabled) {
        ReflectionState r = session_.grade.reflection;
        r.enabled = true;
        session_.reflection_input(r);
    }
    // back within a click of the start: the last window drawn stays. With keys, the drawn window is this frame's key.
    if (drawn) edit_reflection_here(false, [&drawn](ReflectionWindow& w, double&) { w = *drawn; });
    return true;
}

bool MainWindow::reflection_drag_end() {
    if (refl_editing_) {   // 10 Dec 2026
        refl_drag_from_.reset();
        refl_drag_moved_ = false;
        refl_edit_point_ = -1;
        refl_edit_shape_ = false;
        apply_reflection_view();
        place_reflection_overlay();
        return true;
    }
    if (!refl_drawing_) return false;
    if (reflection_here().window.free) {   // 10 Dec 2026: a free shape: the freehand line, or one more point
        const QSize fs = reflection_frame_size();
        const double tol = std::max(1.0, 9.0 * reflection_px_per_screen());
        const bool freehand = refl_drag_moved_ && refl_stroke_.size() >= 3;
        const std::optional<QPointF> click = refl_drag_from_;
        std::vector<QPointF> stroke = std::move(refl_stroke_);
        refl_stroke_.clear();
        refl_drag_from_.reset();
        refl_drag_moved_ = false;
        if (freehand) {
            std::vector<std::array<double, 2>> line;
            for (const QPointF& q : stroke) line.push_back({q.x(), q.y()});
            const auto simple = reflection_simplify(line, std::max(1.0, 0.0015 * std::max(fs.width(), fs.height())));
            std::vector<QPointF> pts;
            for (const auto& q : simple) pts.push_back(QPointF(q[0], q[1]));
            if (pts.size() >= 3) {
                refl_pending_.clear();
                reflection_commit_free(pts);
                set_reflection_drawing(false);
                return true;
            }
        } else if (click) {
            if (refl_pending_.size() >= 3 && std::hypot(click->x() - refl_pending_.front().x(), click->y() - refl_pending_.front().y()) <= tol) {
                set_reflection_drawing(false);   // the first point again: closed (set_reflection_drawing makes the shape)
                return true;
            }
            refl_pending_.push_back(*click);
        }
        sync_reflection_card();
        return true;
    }
    const bool started = refl_drag_from_.has_value(), drew = started && refl_drag_moved_;
    refl_drag_from_.reset();
    refl_drag_moved_ = false;
    if (drew) {
        set_reflection_drawing(false);   // one window per Draw
    } else if (started) {
        log(QStringLiteral("Reflection Draw: a click, not a drag: the window is as it was (drag across the glass)"));
        place_reflection_overlay();
    }
    return true;
}

MasterRequest MainWindow::with_reflection(MasterRequest q) const {
    const ReflectionState& r = session_.grade.reflection;
    // 7 Dec 2026: off where the card says it is off and the viewer does not show it (apply_reflection_view): while a
    // model reconstructs, and while Keep super-whites shows the picture. It was sent with every request, so a Master
    // EXR or a movie made with a model on took the reflection out of a picture the artist had not seen it leave. On the
    // learned ACES 2.0 route it stays: this request is the analytic one (the Export sheet's), where Reflection works.
    q.reflection.enabled = r.enabled && !use_model_ && !headroom_routed();
    q.reflection.window = r.window;
    q.reflection.amount = r.amount;
    q.reflection.glass = r.glass;
    q.reflection.full_removal = r.full_removal;
    q.reflection.protect_shadows = qEnvironmentVariableIntValue("RUDRA_PROTECT_GLASS") == 1;
    q.reflection.glass_falloff = r.glass_falloff;
    q.reflection.view = r.view;
    q.reflection.source_bits = current_frame_ && current_frame_->header.source_bits ? std::clamp(*current_frame_->header.source_bits, 8, 16) : 8;
    q.reflection.seed = current_frame_ ? std::uint32_t(std::max(current_frame_->index, 0)) : 0u;
    q.reflection.keys = r.keys;   // 1.5 (10 Dec 2026): read at the frame graded (MasterJob and the movie export set it)
    q.reflection.frame = current_frame_ ? std::max(current_frame_->index, 0) : std::max(current_, 0);
    return q;
}

// ---- Keys (1.5, 10 Dec 2026, Ahmed) --------------------------------------------------------------------------------
int MainWindow::reflection_key_frame() const { return current_frame_ ? std::max(current_frame_->index, 0) : std::max(current_, 0); }

bool MainWindow::reflection_keys_usable() const {
    if (shot_kind_ == "files" && sequence_clip_.isEmpty()) return false;   // stills opened together: a clip each
    return (scrub_ ? scrub_->count() : int(frames_.size())) > 1;
}

ReflectionState MainWindow::reflection_here() const {
    ReflectionState r = session_.grade.reflection;
    if (r.keys.empty()) return r;
    const int f = reflection_key_frame();
    r.window = reflection_window_at(r.keys, f, r.window);
    r.amount = reflection_amount_at(r.keys, f, r.amount);
    return r;
}

bool MainWindow::reflection_autokey() const { return refl_autokey_ ? refl_autokey_->isChecked() : true; }

double MainWindow::reflection_px_per_screen() const {
#ifdef RUDRA_APP_VIEWER
    QWidget* host = findChild<QWidget*>("viewerHost");
    const QSize fs = reflection_frame_size();
    if (viewer_ && host && !fs.isEmpty()) {
        const PlacedRect pr = place(viewer_->viewport(), ViewSize{double(host->width()), double(host->height())},
                                    ViewSize{double(fs.width()), double(fs.height())});
        if (pr.width > 0) return double(fs.width()) / pr.width;
    }
#endif
    return 1.0;
}

// 10 Dec 2026: a free shape from points drawn in frame pixels, for the whole shot: the window and every key take it
// (Reflection on with it), one undo step. The keys keep their frames and amounts; their own points start again from it.
void MainWindow::reflection_commit_free(const std::vector<QPointF>& px) {
    const QSize fs = reflection_frame_size();
    if (px.size() < 3 || fs.isEmpty()) return;
    std::vector<std::array<double, 2>> pts;
    for (const QPointF& q : px) pts.push_back({q.x(), q.y()});
    ReflectionState r = session_.grade.reflection;
    ReflectionWindow like = reflection_here().window;
    like.free = true;
    const ReflectionWindow drawn = reflection_free_window(pts, fs.width(), fs.height(), like);
    r.enabled = true;
    r.window = drawn;
    for (auto& k : r.keys) {
        const float feather = k.window.feather;
        k.window = drawn;
        k.window.feather = feather;
    }
    session_.set_reflection(r);
    log(QStringLiteral("Reflection: a free shape of %1 points%2").arg(int(drawn.points.size()))
            .arg(r.keys.empty() ? QString() : QStringLiteral(" (every key takes it)")));
    apply_reflection_view();
}

// 10 Dec 2026: a change to the free shape's points themselves (a point added or taken away), in the window and every key
// alike so they keep as many points as each other; one undo step.
void MainWindow::reflection_points_all(const std::function<void(std::vector<std::array<float, 2>>&)>& change) {
    ReflectionState r = session_.grade.reflection;
    if (!r.window.free) return;
    change(r.window.points);
    for (auto& k : r.keys) {
        if (k.window.points.empty()) continue;
        change(k.window.points);
    }
    session_.set_reflection(r);
}

void MainWindow::set_reflection_editing(bool on) {
    if (on) {
        if (!reflection_here().window.free) on = false;
        if (on) {
            if (refl_drawing_) set_reflection_drawing(false);
            if (session_.painted_band() >= 0) arm_mask(-1);
            arm_calibration(-1);
            if (region_pick_armed_) arm_region_pick(false);
            if (clip_pick_armed_) arm_clip_peak(false);
            if (!session_.grade.reflection.enabled) {
                ReflectionState r = session_.grade.reflection;
                r.enabled = true;
                session_.set_reflection(r);
            }
        }
    }
    refl_editing_ = on;
    refl_drag_from_.reset();
    refl_drag_moved_ = false;
    refl_edit_point_ = -1;
    refl_edit_shape_ = false;
    if (refl_edit_ && refl_edit_->isChecked() != on) {
        refl_syncing_ = true;
        refl_edit_->setChecked(on);
        refl_syncing_ = false;
    }
#ifdef RUDRA_APP_VIEWER
    if (viewer_) viewer_->set_paint_mode(on || refl_drawing_ || session_.painted_band() >= 0);
#endif
    if (!on) apply_reflection_view();
    sync_reflection_card();
}

void MainWindow::edit_reflection_here(bool undo_step, const std::function<void(ReflectionWindow&, double&)>& edit) {
    ReflectionState r = session_.grade.reflection;
    const int f = reflection_key_frame();
    const bool on_key = std::any_of(r.keys.begin(), r.keys.end(), [f](const ReflectionKey& x) { return x.frame == f; });
    // 10 Dec 2026, Autokey as in Nuke. On: a change keys this frame (the first key too, on a shot of more than one frame).
    // Off: no keys, the one window; on a key frame, that key; between keys, every key moves by the same change.
    if (reflection_autokey() && r.keys.empty() && reflection_keys_usable() && r.enabled) {
        r.keys.push_back({f, r.window, r.amount});
    }
    if (!reflection_autokey() && !r.keys.empty() && !on_key) {
        const ReflectionWindow before = reflection_window_at(r.keys, f, r.window);
        const double amount_before = reflection_amount_at(r.keys, f, r.amount);
        ReflectionWindow after = before;
        double amount_after = amount_before;
        edit(after, amount_after);
        for (auto& k : r.keys) {
            ReflectionWindow& w = k.window;
            w.cx += after.cx - before.cx, w.cy += after.cy - before.cy;
            w.w = std::max(0.005f, w.w + (after.w - before.w)), w.h = std::max(0.005f, w.h + (after.h - before.h));
            w.angle_deg += after.angle_deg - before.angle_deg;
            w.feather = std::clamp(w.feather + (after.feather - before.feather), -0.5f, 0.5f);
            if (w.points.size() == before.points.size() && after.points.size() == before.points.size())
                for (std::size_t i = 0; i < w.points.size(); ++i)
                    w.points[i] = {w.points[i][0] + (after.points[i][0] - before.points[i][0]),
                                   w.points[i][1] + (after.points[i][1] - before.points[i][1])};
            k.amount = std::clamp(k.amount + (amount_after - amount_before), 0.0, 1.0);
        }
        if (undo_step) session_.set_reflection(r);
        else session_.reflection_input(r);
        return;
    }
    if (r.keys.empty()) {
        edit(r.window, r.amount);
    } else {
        ReflectionKey k{f, reflection_window_at(r.keys, f, r.window), reflection_amount_at(r.keys, f, r.amount)};
        edit(k.window, k.amount);
        k.window.ellipse = r.window.ellipse;
        k.window.free = r.window.free, k.window.smooth = r.window.smooth;   // 10 Dec 2026: the shot's shape
        auto it = std::find_if(r.keys.begin(), r.keys.end(), [f](const ReflectionKey& x) { return x.frame == f; });
        if (it != r.keys.end()) *it = k;
        else r.keys.push_back(k);
        sort_reflection_keys(r.keys);
        if (r.keys.size() == 1) r.window = k.window, r.amount = k.amount;   // 10 Dec 2026: one key is the shot's window too
    }
    if (undo_step) session_.set_reflection(r);
    else session_.reflection_input(r);
}

namespace {
#ifdef RUDRA_HAVE_STILL_DECODE
struct TrackingFrame {
    int width = 0, height = 0;
    std::vector<std::uint8_t> pixels;
    Grey8 view() const { return {pixels.data(), width, height, width}; }
};

TrackingFrame tracking_luma(const SdrImage& image) {
    const double scale = std::min(1.0, 960.0 / std::max(image.width(), image.height()));
    TrackingFrame frame;
    frame.width = std::max(1, int(std::lround(image.width() * scale)));
    frame.height = std::max(1, int(std::lround(image.height() * scale)));
    std::optional<PlanarBuffer> reduced;
    if (scale < 1) reduced = area_resize(image.buffer(), frame.height, frame.width);
    const auto rgb = (reduced ? *reduced : image.buffer()).span();
    const int n = frame.width * frame.height;
    frame.pixels.resize(n);
    for (int i = 0; i < n; ++i) {
        const float y = 0.2126f*rgb[i] + 0.7152f*rgb[i+n] + 0.0722f*rgb[i+2*n];
        frame.pixels[i] = std::uint8_t(std::clamp(y, 0.f, 1.f)*255.f + 0.5f);
    }
    return frame;
}

struct TrackProgress {
    std::atomic<bool> cancelled{false};
    std::atomic<int> done{0};
};
struct TrackResult {
    std::vector<ReflectionKey> keys;
    QString reason;
};
#endif
}  // namespace

void MainWindow::track_reflection(int direction) {
#ifdef RUDRA_HAVE_STILL_DECODE
    const auto original = session_.grade.reflection;
    if (!original.enabled || !reflection_keys_usable() || use_model_ || aces_routed() || headroom_routed()) return;
    if (playing() || waiting_ || !current_frame_ || refl_drawing_ || refl_editing_) {
        statusBar()->showMessage(tr("Pause on a frame and finish drawing or editing before tracking."), 6000);
        return;
    }
    const int start = reflection_key_frame();
    const int lo = scrub_ ? std::max(0, scrub_->in_point()) : 0;
    const int hi = scrub_ && scrub_->out_point() >= 0 ? std::min(scrub_->out_point(), int(frames_.size())-1)
                                                     : int(frames_.size())-1;
    int end = direction > 0 ? hi : lo;
    bool anchor = false;
    for (const auto& key : original.keys) {
        if (key.frame == start) anchor = true;
        if (direction > 0 && key.frame > start) end = std::min(end, key.frame-1);
        if (direction < 0 && key.frame < start) end = std::max(end, key.frame+1);
    }
    if (start < lo || start > hi || (end-start)*direction <= 0) {
        statusBar()->showMessage(tr("No unkeyed frames in that direction within the shot range."), 6000);
        return;
    }
    auto progress = std::make_shared<TrackProgress>();
    const auto paths = std::make_shared<const std::vector<std::filesystem::path>>(frames_);
    const auto here = reflection_here();
    auto work = [paths, movie = shot_video_, exr = exr_input_, fps = play_fps(), progress,
                 start, end, direction, window = here.window]() mutable {
        TrackResult out;
        std::unique_ptr<MovieFeeder> feeder;
        if (movie && direction > 0 && !movie->variable_rate) {
            auto f = MovieFeeder::start(movie->path, fps, start, int(paths->size()), 960, 2, movie->stream);
            if (f) feeder = std::move(*f);
        }
        TrackingFrame previous;
        for (int i = start; !progress->cancelled && i != end+direction; i += direction) {
            TrackingFrame frame;
            if (feeder) {
                if (auto rgb = feeder->take(i)) frame = tracking_luma(*rgb);
                else feeder.reset();
            }
            if (frame.pixels.empty()) {
                auto path = ensure_frame_file(paths->at(std::size_t(i)));
                if (path) {
                    auto decoded = decode_sdr_file(*path, exr);
                    if (decoded) frame = tracking_luma(decoded->rgb);
                }
            }
            if (frame.pixels.empty()) {
                out.reason = QStringLiteral("Could not read frame %1.").arg(i+1);
                break;
            }
            if (i != start) {
                if (!track_reflection_window(previous.view(), frame.view(), window)) {
                    out.reason = QStringLiteral("Lost the match at frame %1. Adjust the window there to continue.").arg(i+1);
                    break;
                }
                out.keys.push_back({i, window, 1.0});
                ++progress->done;
            }
            previous = std::move(frame);
        }
        return out;
    };
    // The worker owns only snapshot data. Cancel or a changed shot discards the entire pass.
    std::shared_ptr<std::future<TrackResult>> task;
    try {
        task = std::make_shared<std::future<TrackResult>>(std::async(std::launch::async, std::move(work)));
    } catch (const std::exception& e) {
        statusBar()->showMessage(tr("Tracking could not start. %1").arg(QString::fromUtf8(e.what())), 10000);
        return;
    }
    auto* dialog = new QProgressDialog(tr("Tracking the reflection window"), tr("Cancel"), 0, std::abs(end-start), this);
    dialog->setObjectName("reflTrackProgress");
    dialog->setWindowModality(Qt::WindowModal);
    dialog->setAutoClose(false);
    dialog->setAutoReset(false);
    dialog->setMinimumDuration(0);
    connect(dialog, &QProgressDialog::canceled, dialog, [progress] { progress->cancelled = true; });
    connect(dialog, &QObject::destroyed, [progress] { progress->cancelled = true; });
    auto* timer = new QTimer(dialog);
    connect(timer, &QTimer::timeout, dialog, [this, timer, task, dialog, progress, paths, original, start, here, anchor, revision = shot_revision_] {
        if (task->wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            if (!progress->cancelled) dialog->setValue(progress->done.load());
            return;
        }
        timer->stop();
        dialog->hide();
        dialog->deleteLater();
        if (progress->cancelled || revision != shot_revision_ || frames_ != *paths || !(session_.grade.reflection == original)) return;
        TrackResult result;
        try { result = task->get(); }
        catch (const std::exception& e) { result.reason = QString::fromUtf8(e.what()); }
        const int count = int(result.keys.size());
        if (count) {
            ReflectionState r = original;
            if (!anchor) r.keys.push_back({start, here.window, here.amount});
            for (auto& k : result.keys) {
                k.amount = reflection_amount_at(original.keys, k.frame, original.amount);
                r.keys.push_back(std::move(k));
            }
            sort_reflection_keys(r.keys);
            session_.set_reflection(r);
        }
        const QString message = tr("Reflection tracked %1 frames. %2").arg(count).arg(result.reason).trimmed();
        statusBar()->showMessage(message, 10000);
        log(message);
    });
    timer->start(60);
    dialog->show();
#else
    (void)direction;
#endif
}

void MainWindow::reflection_toggle_key() {
    if (!session_.grade.reflection.enabled || !reflection_keys_usable()) return;
    const ReflectionState here = reflection_here();
    ReflectionState r = session_.grade.reflection;
    const int f = reflection_key_frame();
    auto it = std::find_if(r.keys.begin(), r.keys.end(), [f](const ReflectionKey& x) { return x.frame == f; });
    if (it != r.keys.end()) {
        r.keys.erase(it);
        // the last key taken away: its window and amount stay for the whole shot, so the picture does not jump
        if (r.keys.empty()) r.window = here.window, r.amount = here.amount;
        log(QStringLiteral("Reflection: key at frame %1 taken away").arg(f + 1));
    } else {
        r.keys.push_back({f, here.window, here.amount});
        sort_reflection_keys(r.keys);
        log(QStringLiteral("Reflection: key at frame %1").arg(f + 1));
    }
    session_.set_reflection(r);
}

void MainWindow::reflection_clear_keys() {
    if (session_.grade.reflection.keys.empty()) return;
    ReflectionState r = reflection_here();   // this frame's window and amount, for the whole shot
    r.keys.clear();
    session_.set_reflection(r);
    log(QStringLiteral("Reflection: keys cleared; the window on this frame is the shot's"));
}

// The frame on screen through the same grade_master the masters use, off the UI thread, when Reflection changes
// anything; otherwise the viewer's own picture (the frame set again if a reflection preview was showing).
void MainWindow::apply_reflection_view() {
#ifdef RUDRA_APP_VIEWER
    if (!viewer_ || !current_frame_) return;
    if (refl_drag_from_) return;   // 6 Dec: while the window is being dragged only its outline moves; the frame follows on release
    const bool route_ok = !use_model_ && !aces_routed() && !headroom_routed();
    MasterRequest q = master_request();
    const bool acts = route_ok && reflection_acts(q.reflection, q.exposure_ev) && !playing();
    if (!acts) {
        // 7 Dec 2026 (review row 56): a preview still being worked out is for a state that no longer holds (an undo, a
        // switch off): it is dropped when it comes back, or the viewer would show a change while the card says none.
        ++refl_gen_;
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
            // The same frame object, not the same index: another clip opened at that frame number is another frame.
            if (img && gen == self->refl_gen_ && self->viewer_ && self->current_frame_ == cur) {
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
