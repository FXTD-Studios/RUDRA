#pragma once

// Compression QC, live (1.5 final; board A8 of the design canvas, approved by Ahmed on 5 Dec 2026: "the looks and
// colours in A7 are perfect, the animation in A6 is perfect, mix it" -> A8, "approved").
//
// The check plays through the whole shot. A worker decodes every step-th frame (about 126 over the shot) and measures it
// with the pixel check's own rule (pixel_scan.hpp: 8 x 8 blocks, a shadow block has at least half its pixels under code
// 64, lifted +3 stops through BT.1886, blocky when its edge step is more than 1.5x its inside step). The page shows it the
// way a finishing suite's QC would:
//   - the viewer: Picture | Lifted (+2/+3/+4 stops) | Heat | Difference (after a clean), the blocks coloured over the
//     picture (blue clean, violet nearly, amber blocky, red very), a x8 magnifier on the worst place with the 8 x 8 grid;
//   - the animation: for every frame read, its blocks build up from the darkest tones (codes 0-10) to the edge of the
//     shadows, with a six-step tracker on the picture; no scan line, no glow;
//   - the QC lane: timecode, a bar a frame read coloured by severity (high >= 20 %, medium >= 13 %), the codec's
//     keyframes, the tone strip (which shade of the shadows the blocks sit in), the events found as flags;
//   - on the right: the verdict, the events (click one to stay on it), the block-grid scope (the step between neighbouring
//     shadow pixels at each of the 8 places in a block: a spike at the block edge is the codec's grid), Export QC report,
//     Clean the shadows.
// After a clean the original and the cleaned copy are read in step: the cleaned copy on screen, Before | After, the
// Difference view, the scope's two sets of bars.

#include <QColor>
#include <QImage>
#include <QString>
#include <QWidget>

#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QLabel;
class QMenu;
class QPushButton;
class QProgressBar;
class QScrollArea;
class QTimer;
class QVBoxLayout;

namespace rudra::app {

// What the check reads.
struct LiveSource {
    std::filesystem::path movie;                 // a movie: one ffmpeg, every step-th frame
    std::function<QImage(int frame)> read;       // otherwise: one frame's 8-bit codes, called on the worker
    int frames = 0;                              // frames in the shot
    double fps = 25.0;
    int width = 0, height = 0;                   // a movie's frame size (0: ffprobe asks)
    int bits = 8;                                // its bits a sample: 8 is read as 8-bit RGB, more as 16-bit
    int timecode = 0;                            // the shot's first frame as a frame count (01:00:00:00 = 90000 at 25)
};

constexpr int kLiveTones = 6;                    // the tone steps: luma codes 0-10, 11-21, 22-31, 32-42, 43-52, 53 and up

// One measured frame.
struct LiveSample {
    int frame = 0;                               // 0-based frame of the shot
    double share = -1.0;                         // blocky shadow blocks / shadow blocks; -1: no shadow blocks
    int shadow = 0, blocky = 0;
    QImage codes;                                // the frame's 8-bit codes, full size (the one-frame check)
    QImage display;                              // the same, at most 1280 wide (the views)
    std::array<QImage, kLiveTones> tones;        // the blocks' colours, one pixel a block, darkest tones first
    std::array<double, kLiveTones> bands{};      // blocky share at each tone (-1: too few blocks)
    std::array<double, 8> phase{};               // the block-grid scope: mean lifted step at each place in a block
    QImage loupe;                                // the worst place, x8, with the 8 x 8 grid
    // Before | After: the original of the same frame (the sample above is the cleaned copy)
    double before_share = -1.0;
    QImage before_codes, before_display, before_loupe;
    std::array<QImage, kLiveTones> before_tones;
    std::array<double, 8> before_phase{};
    QImage diff;                                 // the clean minus the original, lifted, x20 (teal brighter, amber darker)
};

// A stretch of the shot well above the rest.
struct LiveEvent {
    int first = 0, last = 0;                     // frames (0-based) of its first and last measured frame
    int peak_frame = 0;
    double peak = 0.0;                           // its highest blocky share
    bool high = false;                           // >= 20 %, else medium (>= 13 %)
    bool keyframe = false;                       // on or next to one of the codec's keyframes
    std::shared_ptr<const LiveSample> sample;    // its peak frame, kept to be shown again
};

// Measures one frame (8-bit codes) as the check does.
LiveSample live_measure(const QImage& codes, int frame);
// Frames between measured frames: about 126 bars over the shot, at least 1.
int live_step(int frames);
// "01:00:07:17"
QString live_timecode(int frame_count, double fps);

class LiveScanView : public QWidget {
public:
    enum class View { Picture, Lifted, Heat, Difference };

    explicit LiveScanView(QWidget* parent = nullptr);
    ~LiveScanView() override;

    void start(const LiveSource& source, const QString& title);
    // After a clean: the original and the cleaned copy, read in step; level in words ("Light + motion clean").
    void start_compare(const LiveSource& before, const LiveSource& after, const QString& title, const QString& level);
    void stop();                                 // hidden, the worker ended
    void restart();                              // Start again
    bool active() const { return active_; }
    bool done() const { return done_; }
    bool comparing() const { return compare_; }
    bool fast() const { return fast_; }
    void set_fast(bool on);                      // As fast as it can (remembered: pixelScan/liveFast)
    bool paused() const { return paused_; }
    void set_paused(bool on);
    bool showing_after() const { return side_after_; }
    void show_side(bool after);                  // Before | After (comparing)
    void set_cleaning(bool on);                  // a clean is running: the card says so, Stop cleaning
    bool cleaning() const { return cleaning_; }

    View view() const { return view_; }
    void set_view(View v);
    bool blocks() const { return blocks_; }
    void set_blocks(bool on);                    // the blocks' colours over Picture and Lifted
    int lift_ev() const { return lift_ev_; }
    void set_lift_ev(int ev);                    // +2, +3 or +4 stops
    int tone() const;                            // the tone step built so far on the frame on screen (0-5)

    int step() const { return step_; }
    int frames() const { return frames_; }
    int expected() const;                        // measured frames there will be
    int measured() const { return int(series_.size()); }
    const std::vector<double>& series() const { return series_; }            // share a measured frame, -1 none
    const std::vector<double>& before_series() const { return before_series_; }
    const std::vector<int>& series_frames() const { return series_frames_; }
    const std::vector<std::array<double, kLiveTones>>& band_series() const { return band_series_; }
    const std::vector<LiveEvent>& events() const { return events_; }
    const std::vector<int>& keyframes() const { return keyframes_; }
    QString info() const { return info_; }       // "H.264 · 4:2:0 8-bit · 0.08 bits a pixel · ..."
    double average() const;                      // of the measured frames with shadow blocks, 0..1
    double before_average() const;
    int worst_frame() const;                     // 0-based, -1 none
    double worst_share() const;
    int current_frame() const;                   // the frame on screen, 0-based, -1 none
    QImage current_codes() const;                // its 8-bit codes, full size, for the single-frame check
    int focused_event() const { return focus_event_; }   // -1: following the read
    void focus_event(int k);                     // stay on an event (k again, or -1: follow the read again)
    QString error() const { return error_; }
    QString title() const { return title_; }
    QRectF picture_rect() const;                 // where the frame is drawn (tests)
    QRectF lane_rect() const;
    double sweep() const { return sweep_; }
    QString report_text() const;                 // the QC report (CSV)
    bool export_report(const QString& path) const;

    // Tests: waits (running the event loop) until the shot is read and shown, up to ms; true when done.
    bool wait_done(int ms);

    std::function<void()> clean_requested;       // Clean the shadows
    std::function<void()> stop_requested;        // Stop cleaning
    std::function<void()> closed;                // ‹ back, Done, Esc
    std::function<void()> inspect_requested;     // the magnifier: the single-frame check on the frame on screen
    std::function<void(const QString&)> strength_changed;   // Auto / Light / Standard / Strong (clean/shadows)
    std::function<QString()> pick_report_path;   // Export QC report: where to save (a file dialog; tests set it)

protected:
    void paintEvent(class QPaintEvent* e) override;
    void resizeEvent(class QResizeEvent* e) override;
    void keyPressEvent(class QKeyEvent* e) override;
    void mousePressEvent(class QMouseEvent* e) override;

private:
    struct Worker;
    void begin(const LiveSource& a, const std::optional<LiveSource>& b, const QString& title);
    void end_worker();
    void tick();
    bool take_next();
    void commit_current();                       // the frame on screen counts: series, events
    void update_events();
    void sync_panel();
    void sync_events();
    void sync_strength();
    void place_children();
    const LiveSample* shown() const;             // the focused event's frame, else the frame being read
    QImage base_image() const;                   // the view's picture for the frame shown
    void paint_picture(class QPainter& g);
    void paint_lane(class QPainter& g);
    QRectF tool_rect() const;
    double scale_top() const;

    QString title_, level_;
    LiveSource src_;
    std::optional<LiveSource> before_src_;
    int frames_ = 0, step_ = 1;
    double fps_ = 25.0;
    int tc0_ = 0;
    bool active_ = false, done_ = false, paused_ = false, fast_ = false, compare_ = false, side_after_ = true;
    bool cleaning_ = false, waiting_ = false;
    View view_ = View::Lifted;
    bool blocks_ = true;
    int lift_ev_ = 3;
    QString error_, info_;
    std::shared_ptr<const LiveSample> cur_;      // the frame being read (on screen unless an event is focused)
    double sweep_ = 0.0;                         // 0..1 through the frame's tone steps
    bool cur_counted_ = false;
    qint64 last_ms_ = 0;
    std::vector<double> series_, before_series_;
    std::vector<int> series_frames_;
    std::vector<std::array<double, kLiveTones>> band_series_;
    std::vector<LiveEvent> events_;
    std::vector<int> keyframes_;
    int focus_event_ = -1;
    bool focus_manual_ = false;
    mutable QImage lifted_cache_;
    mutable const void* lifted_key_ = nullptr;
    mutable int lifted_key_ev_ = 0;
    mutable bool lifted_key_before_ = false;
    std::shared_ptr<Worker> worker_;
    QTimer* timer_ = nullptr;

    QWidget *head_ = nullptr, *panel_body_ = nullptr, *events_box_ = nullptr, *side_seg_ = nullptr,
            *scope_ = nullptr, *read_row_ = nullptr;
    QScrollArea* panel_ = nullptr;
    QVBoxLayout* events_layout_ = nullptr;
    QLabel *head_title_ = nullptr, *head_sub_ = nullptr, *tc_ = nullptr, *tc_frame_ = nullptr, *verdict_ = nullptr,
           *say_ = nullptr, *read_ = nullptr, *elapsed_ = nullptr, *events_none_ = nullptr, *events_more_ = nullptr, *scope_note_ = nullptr,
           *note_ = nullptr, *key_pill_ = nullptr, *share_pill_ = nullptr, *lift_label_ = nullptr;
    QPushButton *back_ = nullptr, *realtime_ = nullptr, *fast_btn_ = nullptr, *side_before_ = nullptr,
                *side_after_btn_ = nullptr, *pause_ = nullptr, *restart_ = nullptr, *export_ = nullptr,
                *clean_ = nullptr, *stop_clean_ = nullptr, *blocks_btn_ = nullptr, *lift_down_ = nullptr,
                *lift_up_ = nullptr, *strength_ = nullptr;
    std::array<QPushButton*, 4> view_btns_{};
    std::vector<QPushButton*> event_btns_;
    QWidget* lift_box_ = nullptr;
    QString head_sub_full_;
    QColor share_ink_;
    int head_sub_w_ = -1;
    bool key_wanted_ = false, share_wanted_ = false, tags_on_picture_ = false;
    QMenu* strength_menu_ = nullptr;
    QProgressBar* progress_ = nullptr;
};

}  // namespace rudra::app
