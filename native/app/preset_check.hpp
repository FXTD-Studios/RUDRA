#pragma once
// RUDRA --preset-check report.json --movie CLIP --out DIR [--timeout-ms N] (1.5 Step 18, 3 Dec 2026):
// the Deliver presets per screen in the real window. Opens the movie on the analytic route, then for each preset
// (hdr_tv_1000, phone_web_hlg, aces_master): picks it as the "For" menu does, checks the menu shows it and records
// what Render will write (deliver_effective), renders it into DIR as the Render button does, waits for the render
// to end and lists the files it wrote. Then one choice changed by hand must turn the menu to Custom. Every step
// is timed into a JSON report; an existing report path is refused. The files are checked afterwards (ffprobe).
// Developer acceptance only, as --headroom-check; not a user setting.

#include <QString>

namespace rudra::app {

class MainWindow;

struct PresetCheckArgs {
    QString report;
    QString movie;
    QString out;               // the render folder (must exist)
    int timeout_ms = 1800000;  // per render
};

int run_preset_check(MainWindow& w, const PresetCheckArgs& a);

// RUDRA --view-check report.json --movie CLIP --out DIR [--frame N] (3 Dec 2026): the viewer's own pixels for
// "SDR as graded (100 nits)". Opens the movie, steps to frame N, and saves what the viewer draws (its readback,
// the swapchain's pixels) as PNG for side A on SDR (original), on SDR as graded, and for RUDRA's HDR, with each
// picture's mean and 99th-percentile code in the report. The look itself is judged from the pictures.
struct ViewCheckArgs {
    QString report;
    QString movie;
    QString out;
    int frame = 48;
    bool playback = false;  // --playback-check also exercises the live window before the grabs
    int timeout_ms = 60000;
};

int run_view_check(MainWindow& w, const ViewCheckArgs& a);

}  // namespace rudra::app
