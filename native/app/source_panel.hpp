#pragma once
// The Source card (roadmap 3.1): the curve the artist says made the SDR, the
// inverse it implies drawn against the ACES inverse, and three readouts a
// colourist can check by eye (code 118, 235 and 255 in nits). Everything
// here is drawn from core/source_curve.hpp; the choice itself is the
// session's (Session::set_source) and comes back through sync().

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QToolButton>
#include <QWidget>

#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include "rudra/core/calibration.hpp"
#include "rudra/core/curve_strip.hpp"
#include "rudra/core/highlight_end.hpp"
#include "rudra/core/reference_fit.hpp"
#include "rudra/core/source_curve.hpp"
#include "rudra/media/exr_input.hpp"
#include "rudra/media/video_probe.hpp"
#include "rudra/media/still_metadata.hpp"

namespace rudra::app {

// 1.5 final (second design audit): a Picture health row's icon, a 28 px tile in the row's colour: "compression"
// (orange, four blocks) or "dead" (violet, a sensor with one pixel lit).
QLabel* health_icon(const QString& kind, QWidget* parent);


class Seg;
class NoteLabel;

// The plot: SDR code on x, nits on a log y; the ACES inverse in grey, the
// chosen curve in the accent, dashed marks at code 235 and 255.
class SourceCurvePlot : public QWidget {
public:
    explicit SourceCurvePlot(QWidget* parent = nullptr);
    void set_source(SourceCurve source, float corpus_ev);
    // The anchors (3.2): the calibrated curve is drawn over the source's when
    // they describe a monotone one, with a dot per anchor.
    void set_calibration(std::vector<CalibrationPoint> points);
    // The reference (3.4): its target curve drawn in violet with a dot per
    // code the fit saw; replaces the calibrated curve while set.
    void set_reference(ReferenceFit fit);
    QSize sizeHint() const override { return {296, 150}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    SourceCurve source_ = SourceCurve::Unknown;
    float corpus_ev_ = -1.0f;
    std::vector<CalibrationPoint> calibration_;
    ReferenceFit reference_;
};

class SourcePanel : public QWidget {
public:
    explicit SourcePanel(QWidget* parent = nullptr);
    void inspect_source(bool loaded, bool movie, const std::optional<VideoStreamInfo>& stream,
                        const std::optional<StillColour>& still = {}, const std::optional<SourceWhiteProbe>& whites = {},
                        const std::optional<HighlightEnd>& highlights = {});   // 1.5 row 72: the shot's, once read
    // The session's choice, its anchors by slot, and the loaded model's
    // exposure convention.
    void sync(SourceCurve source, const std::vector<CalibrationPoint>& calibration, float corpus_ev,
              const ReferenceFit& reference = {});
    std::function<void(SourceCurve)> picked;
    // 1.5 row 45: the "Try curves" strip under the card's links. Asked for when it opens and when its exposure
    // changes; the app answers with set_curve_strip (the frame on screen through each curve of the menu, made by
    // rudra/core/curve_strip.hpp). No tiles: no frame to show, and the strip says so.
    std::function<void(double ev)> try_curves;
    void set_curve_strip(const std::vector<CurveStripTile>& tiles);
    bool curve_strip_open() const;
    double curve_strip_ev() const { return strip_ev_; }
    // Calibrate (3.2): a slot's pick button was pressed (the app arms the
    // viewer; set_picked() when the click lands), its nits were typed (code -1:
    // keep), or Clear.
    std::function<void(int slot)> arm;
    std::function<void(int slot, int code, double nits)> anchor_changed;
    std::function<void()> cleared;
    // Reference (3.4): Load… was pressed (the app asks for the file and fits
    // it), or its Clear.
    std::function<void()> load_reference;
    std::function<void()> reference_cleared;
    // 1.3 (24 Nov 2026, Ahmed): Check compression, under the reported source. The app measures the JPEG / MP4
    // block grid and cleans it when there is one (Reconstruct > Clean compression is the same action); the line
    // beside the button says what it found. `state`: "" (not checked), "busy", "ok" or "warn"; `button`, when
    // given, the button's new text ("Check compression", "Use the original").
    std::function<void()> check_compression;
    std::function<void()> stop_compression;   // 5 Dec 2026: the row's Stop while a clean runs
    std::function<void()> shadow_clean_changed;   // 1.5: Shadows (clean/shadows) picked
    void set_compression_status(const QString& text, const QString& state, const QString& button = {});
    // Busy: the row's button waits; `stoppable` (a clean is running): it says Stop and stops it.
    void set_compression_busy(bool busy, bool stoppable = false);
    // 29 Nov 2026 (user feedback: "like Nuke"): the shot's EXR colourspace, a Read's colorspace knob. The row is
    // shown with a shot that has EXR frames; a pick comes back through exr_input_picked.
    void set_exr_input(bool shown, ExrInput current);
    std::function<void(ExrInput)> exr_input_picked;
    void set_armed(int slot);          // -1 for none; the button shows it
    int armed() const { return armed_; }
    // A click landed for the armed slot: the code it read goes into the row;
    // nits typed before the click are kept.
    void set_picked(int slot, int code);

private:
    struct Row {
        QPushButton* pick = nullptr;
        QLabel* code = nullptr;
        QLineEdit* nits = nullptr;
        QLabel* delta = nullptr;
    };
    void emit_anchor(int slot, int code);
    Seg* seg_ = nullptr;
    QComboBox* curve_combo_ = nullptr;        // 1.5 final: the curve as one menu (seg_ stays, hidden, for what reads it)
    QLabel* inspection_ = nullptr;            // the whole report (Details)
    // 1.5 (4 Dec 2026, UI review: the report was one wall of text over the curve buttons): what the source is, as
    // rows; one line for what to watch; the suggested curve; the whole report folded under Details.
    void set_summary(const std::vector<std::pair<QString, QString>>& rows, const QString& flag, bool flag_bad,
                     const QString& suggestion, const QString& why);
    QWidget* summary_ = nullptr;
    QWidget* summary_rows_ = nullptr;
    QLabel* flag_ = nullptr;
    QLabel* suggest_ = nullptr;
    QPushButton* details_btn_ = nullptr;
    bool details_open_ = false;
    SourceCurvePlot* plot_ = nullptr;
    QLabel *grey_ = nullptr, *white_ = nullptr, *clip_ = nullptr, *delta_ = nullptr;
    Row rows_[kMaxCalibrationPoints];
    NoteLabel* fit_line_ = nullptr;
    // 6 Dec 2026: the suggested curve, under the Curve menu, with Use (sync_suggestion)
    std::optional<SourceCurve> suggested_;
    QWidget* suggest_row_ = nullptr;
    QPushButton* suggest_use_ = nullptr;
    QLabel* suggest_ok_ = nullptr;
    void sync_suggestion();
    QPushButton* clear_ = nullptr;
    QWidget* calibrate_ = nullptr;
    QPushButton *ref_load_ = nullptr, *ref_clear_ = nullptr;
    QLabel *ref_file_ = nullptr, *ref_exposure_ = nullptr, *ref_residual_ = nullptr, *ref_codes_ = nullptr;
    NoteLabel* ref_line_ = nullptr;
    QWidget* ref_stats_ = nullptr;
    QWidget* compression_ = nullptr;          // the row: shown with a shot
    QPushButton* compression_btn_ = nullptr;
    bool compression_stoppable_ = false;
    QString compression_idle_text_;           // what the button says when no clean runs
    QLabel* compression_line_ = nullptr;      // a NoteLabel
    QComboBox* shadow_combo_ = nullptr;       // 1.5: the shadow clean (Auto, Off, Light, Standard, Strong)
    QWidget* exr_row_ = nullptr;              // 29 Nov 2026: EXR colourspace, with EXR frames
    QComboBox* exr_combo_ = nullptr;
    int armed_ = -1;
    SourceCurve source_ = SourceCurve::Unknown;
    float corpus_ev_ = -1.0f;
    std::vector<CalibrationPoint> calibration_;
    ReferenceFit reference_;
    bool syncing_ = false;
    // 1.5 row 45: the "Try curves" strip
    QPushButton* strip_link_ = nullptr;
    QWidget* strip_ = nullptr;
    QWidget* strip_tiles_ = nullptr;
    QLabel* strip_note_ = nullptr;
    QPushButton *strip_ev_low_ = nullptr, *strip_ev_zero_ = nullptr;
    double strip_ev_ = -2.0;
    std::vector<std::pair<SourceCurve, QToolButton*>> strip_buttons_;
    void sync_strip_checks();
};


}  // namespace rudra::app
