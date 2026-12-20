#pragma once
// 1.5 (29 Nov 2026, PLAN_1_4_BATCH step 5): the sheet before a batch. What the window knows about
// each waiting shot goes in (batch_preflight_gather); a pure check (batch_preflight) says what needs
// a decision before the GPU is tied up for hours: a drive too small for what the batch writes, a
// render name that is already there (the render goes to <name>_2), a Source display that is not what
// the shot's tags suggest, a GPU another program is using, and shots whose size is not known yet.

#include <QString>

#include <vector>

namespace rudra::app {

struct BatchJob;

struct BatchPreflightItem {
    QString title, name;
    QString drive;                  // the render folder's drive (its root), for adding up per drive
    int frames = -1;                // -1: not known (a movie with no range)
    int width = -1, height = -1;    // the output's size; -1: not known
    double bytes_per_pixel = 0.0;   // what the output writes per pixel and frame
    bool ai_fill = false;           // then the AI fill of the master too (GPU, kGenFillBytesPerPixel)
    double master_layer_bytes_per_pixel = 0.0;   // 1.5: the fill's master.R/G/B layer, when kept (ACEScg)
    bool movie_as_still = false;    // 1.5: a MOV was asked of one still: it renders an EXR still
    bool name_taken = false;        // <render folder>/<name> is already there
    bool missing_source = false;
    QString source_display;         // the job's: bt1886, srgb or gamma22
    QString suggested_display;      // what the shot's tags suggest; "" = no suggestion
    bool unsupported_range = false;
};

struct BatchPreflightDrive {
    QString drive;
    qint64 free_bytes = -1;         // -1: not known
};

struct BatchPreflightIssue {
    QString kind;                   // "disk", "missing", "name", "display", "gpu", "unknown", "still"
    bool blocking = false;          // the batch must not start
    QString text;
};

struct BatchPreflight {
    bool ok = true;                 // nothing blocking
    int jobs = 0, frames = 0;       // frames: of the jobs whose length is known
    double need_gb = 0.0, minutes = 0.0;
    std::vector<BatchPreflightIssue> issues;
    QString summary;                // one line: "4 shots, 812 frames, about 95 min, about 61 GB"
};

constexpr double kBatchMasterSecPerFrame = 3.0;   // learned master, RTX 4090 class, 1080p: a rough figure
constexpr int kBatchGpuBusyPct = 30;

// sec_per_frame <= 0: kBatchMasterSecPerFrame. gpu_util_pct < 0: not known (no warning).
BatchPreflight batch_preflight(const std::vector<BatchPreflightItem>& items, const std::vector<BatchPreflightDrive>& drives,
                               int gpu_util_pct, double sec_per_frame = 0.0);
// Bytes one item writes (master + AI fill), or -1 when its length or size is not known.
double batch_item_need_bytes(const BatchPreflightItem& it);

// The sheet's text: the summary, then one line per issue (blocking ones first).
QString batch_preflight_text(const BatchPreflight& p);

// Bytes per pixel and frame of what a job writes (EXR float/half, DPX, the movie codecs), before the AI fill.
double batch_output_bytes_per_pixel(const BatchJob& j);
// The window's side: each waiting job's item (sizes from the image headers, the movie's range when it has
// one), and every render drive's free space (QStorageInfo).
void batch_preflight_gather(const std::vector<const BatchJob*>& jobs, std::vector<BatchPreflightItem>* items,
                            std::vector<BatchPreflightDrive>* drives);

}  // namespace rudra::app
