#pragma once
// The pixel check (1.5, 4 Dec 2026, Ahmed: "a visualizer in the viewer while it checks the compression, pixel by
// pixel"; direction E of the mockups, approved with the inspector as a mini viewer over the picture).
//
// Check compression first shows, on the frame on screen, what the check looks for: every 8 x 8 block read lifted
// +3 stops, the way a raised exposure shows it. A scan runs across the picture band by band; behind it each block is
// marked clean (green), blocky (amber to red) or not shadow (left alone); a cursor hops to the blocks the scan finds.
// The pixel inspector, a small widget in a corner of the picture, shows the 16 x 16 pixels around the cursor with
// their codes, which rows and columns step at the codec's block edge, one row's profile, and the block's verdict; it
// moves out of the cursor's way, goes to another corner on a click, and hides to a pill (remembered). When the scan
// ends, a card gives the share of blocky shadow blocks and the next step (clean the shadows, or check the whole shot).
// A click on the picture inspects that block. Nothing here changes the picture or any render.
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
    void start(const QImage& frame, const QString& title, double seconds = 15.0);
    void stop();                                   // hidden, nothing running
    bool active() const { return active_; }
    bool finished() const { return progress_ >= double(order_.size()); }
    void finish_now();                             // the whole picture, the card (tests; the End key)
    void set_paused(bool on);
    bool paused() const { return paused_; }
    const BlockScan& result() const { return scan_; }
    int selected_block() const { return sel_; }
    void select_block(int index);                  // pauses on it
    void select_worst();
    PixelInspector* inspector() const { return insp_; }
    bool inspector_shown() const;
    void set_inspector_shown(bool on);             // remembered (pixelScan/inspector)
    QRectF picture_rect() const;                   // where the frame is drawn
    int counted_clean() const { return seen_[1]; }
    int counted_blocky() const { return seen_[2]; }
    int counted_skip() const { return seen_[0]; }
    std::function<void()> clean_requested;         // the card's button
    std::function<void()> closed;                  // Close or Esc

protected:
    void paintEvent(class QPaintEvent* e) override;
    void mousePressEvent(class QMouseEvent* e) override;
    void resizeEvent(class QResizeEvent* e) override;
    void keyPressEvent(class QKeyEvent* e) override;

private:
    void tick();
    void place_children();
    void count_to(double progress);
    int front_block() const;                       // the block the scan has reached
    void show_card();
    void sync_bar();
    void set_cursor(int index);
    QRectF block_rect(int index) const;
    QPointF block_centre(int index) const;

    bool active_ = false, paused_ = false;
    int overlay_ = 0;                              // 0 block map, 1 heat, 2 lifted only
    int speed_ = 1;
    QImage frame_, lifted_, map_, heat_;
    std::vector<std::uint8_t> luma_;
    BlockScan scan_;
    std::vector<int> order_;                       // the blocks in scan order (bands, serpentine)
    std::vector<int> rank_;                        // block -> its place in order_
    int band_rows_ = 4;
    double progress_ = 0.0, rate_ = 1000.0;        // blocks done; blocks a second
    double hop_ = 0.0;                             // seconds since the cursor last moved
    int sel_ = -1, cursor_ = -1, worst_ = -1;
    int seen_[3] = {0, 0, 0};
    int counted_ = 0;                              // blocks of order_ counted into seen_
    QString title_;
    QTimer* timer_ = nullptr;
    qint64 last_ms_ = 0;
    PixelInspector* insp_ = nullptr;
    QPushButton* pill_ = nullptr;
    QWidget* bar_ = nullptr;
    QPushButton *play_ = nullptr, *map_btn_ = nullptr, *speed_btn_ = nullptr;
    QLabel* count_ = nullptr;
    double frame_grid_ = 1.0;
    bool narrow_ = false;
    QWidget* card_ = nullptr;
    QLabel* card_title_ = nullptr;
    QLabel* card_text_ = nullptr;
    QPushButton* card_go_ = nullptr;
    int corner_ = -1;                              // -1: on its own (top right, out of the cursor's way)
    friend class PixelInspector;
};

// The mini viewer over the picture: the 16 x 16 pixels around the selected block.
class PixelInspector : public QWidget {
public:
    explicit PixelInspector(PixelScanView* view);
    void set_block(int index);
    const BlockDetail& detail() const { return detail_; }
    int block() const { return block_; }
    QPushButton* corner_button() const { return corner_; }
    QPushButton* hide_button() const { return hide_; }
    QString verdict_text() const;
    void fit(int height);                          // smaller cells (and no codes, no profile) in a short viewer
    int cell() const { return cell_; }

protected:
    void paintEvent(class QPaintEvent* e) override;
    void mousePressEvent(class QMouseEvent* e) override;

private:
    PixelScanView* view_;
    int block_ = -1;
    QPushButton *corner_ = nullptr, *hide_ = nullptr;
    BlockDetail detail_;
    int cell_ = 15;
    bool plot_ = true;
};

}  // namespace rudra::app
