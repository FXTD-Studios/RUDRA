#pragma once
// AI fill in After Effects and Premiere Pro (23 Dec 2026): what adobe/plugin.cpp's buttons do, without the SDK, so it is
// built and tested everywhere. The work is the OFX plug-in's (ofx/ofx_process.hpp, ofx/fill_store.hpp): Generate starts
// collecting, each frame the host renders at full size is stored, the last one starts the fill beside the host
// (rudra/genfill/ofx_job.py), and the stored fill is shown from then on, for the settings and codes it was made with.
//
// What Adobe's hosts need besides:
//   FillState   a parameter of its own (arbitrary data, hidden): the prompt (these effects have no text parameter), the
//               effect's shot id, the frames Generate took, and a number that changes when the picture may have, so the
//               host renders again. It is saved with the project, copied with the effect and undone with it.
//   the frames  are counted from the clip's own first frame, 1, in every message and in From / To: layer time (After
//               Effects) and clip time (Premiere) mean nothing to the artist. Settings::clip_key tells two pieces of one
//               clip apart.
//   Ui          the prompt's window, messages and the progress window (adobe_ui_win.cpp, adobe_ui_mac.mm; the tests give their own).
//
// Adobe documents that an effect must not check out layers while it handles its controls, so the frames are taken from
// the host's own renders, as OFX does.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "adobe_pixels.hpp"

namespace rudra_adobe {

struct FillState {
    std::string shot_id;             // rudra_ofx::new_shot_id at the first press; "" before
    std::string prompt;              // UTF-8, at most kMaxPrompt bytes
    std::int32_t origin = 0;         // the host's frame number of the clip's first frame, as Generate found it
    std::int32_t first = 0, count = 0;   // the frames Generate took, 1 the clip's first; count 0: no Generate yet
    std::int32_t take = 0;           // up by one when Generate replaces a fill whose picture has changed since
    std::uint32_t shown = 0;         // another number when the picture may have changed
};
constexpr std::size_t kMaxPrompt = 2000;
constexpr std::size_t kStateBytes = 2080;   // the parameter's size in projects: never changed
std::vector<unsigned char> pack(const FillState& s);             // kStateBytes bytes, little-endian
FillState unpack(const void* data, std::size_t bytes);           // a FillState of defaults for anything not packed so
std::string trim_prompt(const std::string& s);                   // one line, no control characters, cut at a whole character

// The host's clip in its own frame numbers.
struct Clip {
    int first = 0, last = 0;         // every frame of it that renders
    int current = 0;                 // the frame the host is at
};
// A time in units of 1/scale s, one frame `step` units long, as a frame number (rounded to the nearest).
int frame_at(std::int64_t time, std::int64_t step);
// After Effects: the layer's in and out, seconds in layer time (either order: a reversed layer), and a frame's length.
Clip layer_clip(double in_s, double out_s, double frame_s, int current);
// Premiere Pro: the playhead's frame in the effect's time, the clip's frames, and how far into the clip the playhead is
// (-1: not known; the clip is then taken from the playhead on, as the OFX plug-in does in Resolve).
Clip timeline_clip(int current, int duration, int into_clip);

struct Ui {
    // The prompt's window: `text` in and out; `note` a line above it. False when cancelled.
    std::function<bool(std::string& text, const std::string& note)> edit_prompt;
    std::function<void(const std::string&)> message;
    std::function<bool(const std::string&)> confirm;
    // The progress window, on a thread of its own: it asks `poll` twice a second and calls `cancel` when Cancel is
    // pressed ("" or why not). One at a time: a new one takes its place.
    struct Progress {
        std::string text;
        double fraction = 0.0;
        bool ended = false;          // nothing more to wait for: Cancel becomes Close
    };
    std::function<void(std::function<Progress()> poll, std::function<std::string()> cancel)> progress;
    std::function<void()> close_progress;
    // Called over and over while the host's thread waits (Suggest prompt), where the progress window lives on that thread: a
    // Mac's. It serves that window, Cancel included, and nothing of the host's. Not set on Windows (25 Dec 2026).
    std::function<void()> serve;
};

// This render's or press's settings: the effect's parameters and its state, at the host's frame `frame`.
rudra_ofx::Settings fill_settings(const Params& p, const FillState& st, const std::string& host_label, int frame, bool full_size);
// The effect on one image with AI fill: adobe_pixels.hpp's render with these settings, and the frame kept for Suggest.
rudra_ofx::Outcome render_fill(const Params& p, const FillState& st, const std::string& host_label, int frame, bool full_size,
                               const Image& in, const Image& out);
// What a rendered frame depends on besides the parameters (the fill's state on the disk), for the host's frame cache;
// "off" when AI fill is off, and never empty.
std::string cache_token(const rudra_ofx::Settings& s);

enum class Press { ai_fill, prompt, suggest, generate, cancel, refresh, clear };
struct Pressed {
    bool state = false;     // `st` changed: hand it back to the host
    bool turn_on = false;   // set the AI fill checkbox
};
Pressed press(Press what, const Params& p, FillState& st, const std::string& host_label, const Clip& clip, const Ui& ui);

// Whether a button's message is a press. Premiere sends one press twice, and After Effects sends every supervised
// control's when the effect is Reset, buttons included: a message within kPressGap seconds of the last one's end is
// neither. `now`: seconds, steady.
constexpr double kPressGap = 0.15;
class PressFilter {
public:
    bool accept(double now) const { return now - last_ > kPressGap; }
    void done(double now) { last_ = now; }

private:
    double last_ = -1e9;
};

// <temp>/rudra_adobe.log (RUDRA_OFX_LOG_DIR instead, when set): what a press did and why a frame was not taken.
void log(const std::string& line);

// The plug-in goes: the learned engine ends.
void shut_down();

}  // namespace rudra_adobe
