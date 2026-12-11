#pragma once
// The pixel check (1.5, 4 Dec 2026, Ahmed: "a visualizer in the viewer while it checks the compression, pixel by
// pixel"; direction E of the mockups, approved with the inspector as a mini viewer over the picture).
//
// Check compression first shows, on the frame on screen, what the check looks for: every 8 x 8 block read lifted
// +3 stops, the way a raised exposure shows it. A glowing scan line runs down the picture; behind it the shadows show
// lifted, each block marked clean (green), blocky (amber to red) or not shadow (left alone); ahead of it the picture is
// dimmed. A loupe beside the cursor shows the real 16 x 16 pixels around it, lifted and magnified, with the block's
// 8 x 8 edges in amber and its verdict under it; it follows the scan and stops on the worst block just read
// (design F1, 4 Dec 2026, after the design audit). The panel on the right says how much is read and, in words, how
// many shadow blocks show the codec's grid so far; when the scan ends it gives the share and the next step (clean the
// shadows, or check the whole shot). A click on the picture inspects that block. Nothing changes the picture or a render.
//
// A block is blocky when it is mostly shadow (half its pixels under code 64) and, lifted +3 EV, the step across its
// right and bottom edges is more than 1.5 times the step inside it (as tools/step15 and the mockup measured).
#include <QImage>
#include <QWidget>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

class QPushButton;
class QCheckBox;
class QLabel;
class QTimer;

namespace rudra::app {

enum BlockKind : std::uint8_t { kBlockSkip = 0, kBlockClean = 1, kBlockBlocky = 2 };

struct BlockScan {
    int width = 0, height = 0, cols = 0, rows = 0;
    std::vector<std::uint8_t> kind;     // cols x rows, BlockKind
    std::vector<float> ratio, shadow;   // edge step / inside step (+3 EV); share of pixels under code 64
    int clean = 0, blocky = 0, skip = 0;
    double blocky_share() const { return clean + blocky > 0 ? double(blocky) / double(clean + blocky) : 0.0; }
    int index(int bx, int by) const { return by * cols + bx; }
};

constexpr int kScanBlock = 8;
constexpr int kScanShadowCode = 64;      // 25 % of the 8-bit range
constexpr double kScanBlockyRatio = 1.5;
constexpr double kScanLiftEv = 3.0;

// 8-bit luma (Rec.709 weights) of an RGB picture.
std::vector<std::uint8_t> scan_luma(const QImage& rgb);
// Every whole 8 x 8 block of a luma plane.
BlockScan scan_blocks(const std::uint8_t* luma, int width, int height, std::ptrdiff_t stride);
// The picture as a raised exposure shows it (each channel through BT.1886, times 2^ev, back), and the blocks' map
// (ARGB, the frame's size): clean faint green, blocky amber to red, not shadow clear.
QImage scan_lifted(const QImage& rgb, double ev = kScanLiftEv);
QImage scan_block_map(const BlockScan& s);   // one pixel a block
QImage scan_heat(const BlockScan& s);        // one pixel a block: the edge ratio, blue (none) to red, shadow blocks only
// The edge and inside steps of one block (+3 EV, codes), the rows' and columns' steps across its right and bottom
// edges, and the ratio; what the inspector shows.
struct BlockDetail {
    double edge = 0, inside = 0, ratio = 0, shadow = 0;
    double row_edge[8] = {}, col_edge[8] = {};
    double row_inside[8] = {};
};
BlockDetail scan_block_detail(const std::uint8_t* luma, int width, int height, std::ptrdiff_t stride, int bx, int by);
double scan_lift_code(int code);             // a code lifted +3 EV, as a code
double scan_code_nits(int code);             // BT.1886 on a 100-nit display

class PixelInspector;

class PixelScanView : public QWidget {
public:
    explicit PixelScanView(QWidget* parent = nullptr);
    // Start on this frame (RGB): the blocks are measured at once, the scan then shows them over `seconds`.
    // seconds <= 0 (1.5 final, design audit): no scan, the result at once.
    void start(const QImage& frame, const QString& title, double seconds = 15.0);
    // After a clean (1.5 final): the same frame before and after, the result of each at once, a Before | After clean
    // switch over the panel, and the share of blocky shadow blocks before -> after. `level` is the strength used.
    void show_compare(const QImage& before, const QImage& after, const QString& title, const QString& level);
    bool comparing() const { return compare_; }
    bool showing_after() const { return compare_ && side_after_; }
    void show_side(bool after);
    // A clean is running (Clean skies starts one when a compressed shot opens): the card says so, its button waits,
    // and the window brings the check back Before | After when the clean is done.
    void set_cleaning(bool on);
    bool cleaning() const { return cleaning_; }
    const QImage& frame() const { return frame_; }
    double before_share() const { return before_share_; }
    double after_share() const { return after_share_; }
    void stop();                                   // hidden, nothing running
    bool active() const { return active_; }
    bool finished() const { return progress_ >= double(order_.size()); }
    void finish_now();                             // the whole picture, the verdict (Skip to result; the End key)
    void set_paused(bool on);
    bool paused() const { return paused_; }
    const BlockScan& result() const { return scan_; }
    int selected_block() const { return sel_; }
    void select_block(int index);                  // pauses on it
    void select_worst();
    PixelInspector* inspector() const { return insp_; }   // the loupe
    bool inspector_shown() const;
    void set_inspector_shown(bool on);             // remembered (pixelScan/inspector); the I key
    QRectF picture_rect() const;                   // where the frame is drawn
    QRectF block_rect(int index) const;            // a block on screen
    int counted_clean() const { return seen_[1]; }
    int counted_blocky() const { return seen_[2]; }
    int counted_skip() const { return seen_[0]; }
    std::function<void()> clean_requested;         // the verdict's button
    std::function<void(const QString&)> strength_changed;   // the card's Auto / Light / Standard / Strong (clean/shadows)
    std::function<void()> closed;                  // Close, Not now or Esc
    std::function<void()> stop_requested;          // 5 Dec 2026: Stop cleaning, while a clean runs

protected:
    void paintEvent(class QPaintEvent* e) override;
    void mousePressEvent(class QMouseEvent* e) override;
    void resizeEvent(class QResizeEvent* e) override;
    void keyPressEvent(class QKeyEvent* e) override;

private:
    void load(const QImage& frame);                // measures the frame: the blocks, the lifted picture, the maps
    void sync_strength();
    void tick();
    void place_children();
    void count_to(double progress);
    int front_block() const;                       // the block the scan has reached
    void sync_panel();
    void set_cursor(int index);

    bool active_ = false, paused_ = false;
    int overlay_ = 0;                              // 0 block map, 1 heat, 2 lifted only (the M key)
    int speed_ = 1;
    QImage frame_, lifted_, map_, heat_;
    std::vector<std::uint8_t> luma_;
    BlockScan scan_;
    std::vector<int> order_;                       // the blocks in scan order (rows, serpentine)
    std::vector<int> rank_;                        // block -> its place in order_
    double progress_ = 0.0, rate_ = 1000.0;        // blocks done; blocks a second
    double hop_ = 0.0;                             // seconds the cursor still dwells
    int sel_ = -1, cursor_ = -1, worst_ = -1;
    int seen_[3] = {0, 0, 0};
    int counted_ = 0;                              // blocks of order_ counted into seen_
    QString title_;
    QTimer* timer_ = nullptr;
    qint64 last_ms_ = 0;
    double frame_grid_ = 1.0;
    PixelInspector* insp_ = nullptr;
    QWidget* panel_ = nullptr;                     // the right-hand panel
    QLabel *big_ = nullptr, *big_sub_ = nullptr, *say_ = nullptr, *legend_ = nullptr, *what_ = nullptr;
    QWidget* bar_ = nullptr;                       // clean / blocky / not read yet
    QWidget* reading_ = nullptr;                   // Pause, Skip to result
    QPushButton *play_ = nullptr, *skip_ = nullptr;
    QWidget* card_ = nullptr;                      // the verdict's card
    QWidget* strength_ = nullptr;                  // the card's strength row
    QLabel* strength_note_ = nullptr;
    QCheckBox* motion_ = nullptr;                  // 5 Dec 2026: Clean in time too (clean/motion)
    QWidget* compare_bar_ = nullptr;               // Before | After clean
    QPushButton *side_before_ = nullptr, *side_after_btn_ = nullptr;
    bool compare_ = false, side_after_ = true, cleaning_ = false;
    QImage before_frame_, after_frame_;
    double before_share_ = 0, after_share_ = 0;
    QString compare_level_;
    QLabel* card_text_ = nullptr;
    QPushButton* card_go_ = nullptr;
    friend class PixelInspector;
};

// The loupe: the 16 x 16 pixels around the cursor's block, lifted +3 EV, magnified, its 8 x 8 edges in amber, and
// the block's verdict under it.
class PixelInspector : public QWidget {
public:
    explicit PixelInspector(PixelScanView* view);
    void set_block(int index);
    int block() const { return block_; }
    const BlockDetail& detail() const { return detail_; }
    QString verdict_text() const;                  // "Blocky: edge steps 4.3x the inside", "Clean: ...", "Not shadow: ..."
    void set_zoom(int zoom);                       // screen pixels per picture pixel (6 to 14: the loupe fits the picture)
    int zoom() const { return zoom_; }
    QRect loupe_rect() const;                      // the pixels, in the widget (the verdict pill is under them)
    static constexpr int kCells = 16, kCaption = 34, kPillWidth = 260;

protected:
    void paintEvent(class QPaintEvent* e) override;
    void mousePressEvent(class QMouseEvent* e) override;

private:
    PixelScanView* view_;
    int block_ = -1;
    int zoom_ = 14;
    BlockDetail detail_;
};

}  // namespace rudra::app
