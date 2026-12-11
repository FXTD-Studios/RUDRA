#pragma once
// Reviewing an AI fill before it reaches a client (28 Oct 2026 review), and
// where its model lives.
//
// The fill (rudra/genfill/run.py) writes, beside its EXRs, review/<frame>.a.png
// (the master), .b.png (the fill) and .mask.png (rudra.generated), 3 stops down
// so the invented highlights show, and genfill.json lists every frame's
// generated share and the flicker the fill adds (stops of frame-to-frame change
// beyond the master's own). The review window pages through the frames with A
// (master), B (fill) and the mask, and flags the frames that jump.
// No Q_OBJECT (as elsewhere in the app): connections are lambdas.

#include <QDialog>
#include <QPointer>
#include <QProcess>
#include <QString>

#include <optional>
#include <vector>

class QLabel;
class QTreeWidget;

namespace rudra::app {

struct GenFillReview {
    struct Frame {
        QString name;
        double generated = 0;              // share of pixels the fill invented
        std::optional<double> temporal;    // stops of flicker the fill adds (none for the first frame)
        bool flagged = false;
        QString a, b, mask;                // the review pictures ("" when missing)
    };
    QString dir;
    std::vector<Frame> frames;
    double flag_stops = 0.25;
    double review_stops = -3;
    QString model;
    // 1.5 row 60: a fill stopped part-way (genfill.json's stats: cancelled, or complete false), and its shot's frames
    bool stopped = false;
    int frames_total = 0;
    int flagged() const;
};

// genfill.json of a fill folder and its review pictures; nullopt and `why` when it is not one.
std::optional<GenFillReview> read_genfill_review(const QString& fill_dir, QString* why = nullptr);

class GenFillReviewDialog : public QDialog {
public:
    GenFillReviewDialog(GenFillReview review, QWidget* parent = nullptr);
    // "a", "b" or "mask"; the frame shown.
    void show_frame(int index, const QString& which);
    QString showing() const { return which_; }
    int current() const { return index_; }

protected:
    void keyPressEvent(class QKeyEvent* e) override;
    void resizeEvent(class QResizeEvent* e) override;

private:
    void refresh();
    GenFillReview r_;
    QTreeWidget* list_ = nullptr;
    QLabel* image_ = nullptr;
    QLabel* caption_ = nullptr;
    int index_ = 0;
    QString which_ = "b";
};

// Where the AI fill's parts are: the Python, the repository, Wan2.1-VACE and the LoRA.
// Paths saved in QSettings (genfill/python, repo, base, lora); Check says what is missing.
class GenFillSetupDialog : public QDialog {
public:
    explicit GenFillSetupDialog(QWidget* parent = nullptr);
    // Each part's box and mark from a fresh search (6 Nov 2026): the path found automatically
    // as the box's grey text, a tick or a cross beside it.
    void refresh_found();
    // 1.3.2: closing the window while the setup runs asks first, then stops all of it.
    void reject() override;
    // 1.3.2: Set up automatically without its question (Check this computer's Install selected: the tick was the answer).
    void start_automatic();

private:
    QPointer<QProcess> setup_;   // "Set up automatically"'s run, while there is one
    bool skip_question_ = false;
};

}  // namespace rudra::app
