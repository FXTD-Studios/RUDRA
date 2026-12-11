#pragma once
// The AI fill (RUDRA layer 3, 27 Oct 2026): `python -m rudra.genfill.run` over a learned
// master's EXR folder (a Wan2.1-VACE LoRA trained on RUDRA's own data fills only the
// fully clipped highlights and crushed shadows; no 8-bit code of the master's SDR view
// changes). The app runs it as a QProcess after a learned EXR render and reads its JSON
// lines: ready, progress (window / step), frame (index of N), done, error.
//
// Where things are (QSettings, else the first that exists of: <app>/models/genfill,
// <repo>/models/genfill, $RUDRA_GENFILL_DIR, then the training workstation's folders;
// Reconstruct > AI generation > Setup… (Deliver > AI fill until 21 Nov 2026) sets and checks them, 28 Oct 2026 review):
//   genfill/python   the Python with torch, diffusers, peft, OpenEXR, OCIO  (<repo>/.venv/Scripts/python.exe)
//   genfill/repo     the RUDRA repository (rudra/genfill/run.py)            (found beside the app, upwards)
//   genfill/base     Wan2.1-VACE-1.3B-diffusers                              (<root>/Wan2.1-VACE-1.3B-diffusers)
//   genfill/lora     rudra_genfill.safetensors                               (<root>/rudra_genfill.safetensors)
// No Q_OBJECT (as elsewhere in the app): listeners are callbacks.

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "json_lines.hpp"

#include <filesystem>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

class QObject;
class QProcess;

namespace rudra::app {

struct GenFillSetup {
    std::filesystem::path python, repo, base, lora;
    // 4 Nov 2026: which LoRA this is. A saved path is kept while it exists, so an
    // older LoRA (genfill v1, v2) could run as "Ready"; the identity says so.
    bool lora_is_v3 = false;
    std::filesystem::path v3_found;   // a verified v3 among the candidates, when there is one
    // 12 Nov 2026: the setup of the region re-render (v4). `lora` is then the v4 LoRA, and the
    // fill starts with the settings v4 was tested with (feather 8, the model's own brightness).
    bool rerender = false;
    // 1.3: the region LoRA is AI fill v5 (research_genfill_v5d_thin_20261123): the fill then also takes
    // --rerender-hold-clipped thin and the v5e finish (research_genfill_v5e_20261124). False with v4.3, which runs
    // exactly as in 1.2.9.
    bool v5 = false;
};

// The published AI fill v3 LoRA (docs/MODELS.md; PUBLISH_HF_MODELS.ps1).
inline constexpr const char* kGenFillV3Sha256 = "9fff7eb8492ae62619a126d302d9c940403b2e4aa03e02daf79d98142008238a";
// The v4 LoRA, loaded only by the region re-render: since 15 Nov 2026 the v4.2 training
// (research_genfill_v4_2_20261114), run as configs/experiments/research_genfill_v4_3_20261115.json.
// Experimental; release_authorized false until that decision rule is settled.
inline constexpr const char* kGenFillV4Sha256 = "406b1dc7b7d3ada5406b396a6aa8c7e5ec9eac8d0be0d04e8038d68b5bf1b390";
// 1.3 (23 Nov 2026): AI fill v5, the region re-render's LoRA of research_genfill_v5_20261122, run with the
// 1.3 finish (--rerender-hold-clipped thin; configs/experiments/research_genfill_v5d_thin_20261123.json). Preferred
// over v4.3 where both are installed. Experimental, as every AI fill.
inline constexpr const char* kGenFillV5Sha256 = "5c5d4ab4107088f86bdc8213ae2ec21c1a882cc6d942141f0e12fb7733fda5e6";
// The hold v5 runs with (composite.finish_rerender hold): steady only inside thin clipped shapes (a strip light,
// a tube, a small lamp). Not the 7-frame median (v5c: Porch failed) nor the hold everywhere (v5b: 09V's antenna ghosts).
inline constexpr const char* kGenFillV5Hold = "thin";
// 1.3 (24 Nov 2026, configs/experiments/research_genfill_v5e_20261124.json): with v5 the crossfade's mix settles
// while the code it follows stays near where it was (--rerender-blend-still), and a held thin shape keeps more of
// its last frame for a jump (--rerender-hold-calm). 01V and 03V flickered without them (analytic T 0.164, 0.173;
// replayed with them 0.079, 0.094). On the learned route also --rerender-cap-master and --mask-first-frame.
inline constexpr const char* kGenFillV5BlendStill = "0.95";
inline constexpr const char* kGenFillV5HoldCalm = "0.95";
// SHA-256 of a file, cached in QSettings by path, size and modification time
// (a LoRA is ~100 MB and the setup is asked often). Empty when unreadable.
QString genfill_file_sha256(const std::filesystem::path& file);
// Whether `file` is the published v3 LoRA (or `expected`, for tests).
bool genfill_lora_is_v3(const std::filesystem::path& file, const QString& expected = QString::fromLatin1(kGenFillV3Sha256));
// The setup's one-line status, with the LoRA's identity (the dialog and Deliver use it).
QString genfill_ready_text(const GenFillSetup& s);

struct GenFillOptions {
    int tau_high = 250;   // 8-bit code: >= is a clipped highlight to fill (256 = none)
    int tau_low = -1;     // 8-bit code: <= is a crushed shadow to fill (-1 = none; v1.1 default off)
    int seed = 0;
    int steps = 20;       // 1.5 (steps test, 1 Dec 2026): 30 before; 15 passed only just, 12 showed stripes
    double brightness = 0.0;  // v3: the artist's offset in stops over the estimated brightness (-3..+3)
    QString prompt_highlight, prompt_shadow;
    // RUDRA 1.1 (5 Nov 2026), priority 2. Each is sent only when not its default, so a fill
    // with the defaults runs the command line it always did.
    double prompt_strength = 1.0;   // how strongly a region prompt steers its region (0..2; 1 = as v3 was gated)
    double shape_gain = 1.0;        // detail strength: how much the drawn shape varies the brightness (0..2)
    QString region_json;            // the grade's reconstruction region (deliver reconstruction_region_json); "" = none
    // RUDRA 1.1 priority 5: a frame whose fill flickers for one frame is written as the master's own
    // (--fallback regions since 1.3.1: a flickering fill region goes back to the master, the rest of the frame keeps its fill). Off here so a bare GenFillOptions is v3; Deliver turns it on by default.
    bool fallback = false;
    // 7 Nov 2026: the model draws only the box around what the shot fills, at its working size
    // (--focus region): more detail where the fill is. Off = v3 (the whole frame, as gated).
    bool focus_region = false;
    QString glob;         // the master folder's frames to fill ("SH010.*.exr"); "" = every EXR there
    // 12 Nov 2026, experimental: AI fill v4, region re-render. The whole bright region is drawn again
    // from the source's codes (v3 fills only the fully clipped pixels), with the v4 LoRA and the
    // amended inference of 11 Nov: tau-high 240, feather 8, the source's colour with 0.3 of the
    // model's, the level 3.3 SDR whites, 0.8 of the previous frame's luminance kept. The SDR codes
    // inside the region are NOT kept. Off = v3. `source`, `source_start` and `condition` are filled
    // in when a fill starts (the shot, its first frame in the master, the route's inverse).
    bool rerender = false;
    QString source;                 // the movie, or the folder of stills, the master was made from
    int source_start = 0;           // the source frame of the master's first frame
    QString condition = QStringLiteral("bt1886");   // "bt1886" (the analytic route) or "aces" (the learned one)
    // 1.2.7 (multi-role review of 1.2.6): v4.3 leaves thin, broken-up and small parts of its region
    // (a floor grating, a railing, a practical lamp) to the master (--rerender-keep-detail,
    // composite.detail_keep_weight). Off = v4.3 as its checks ran.
    bool rerender_keep_detail = false;
    bool keep_master_layer = false;  // 1.5: the picture before the fill as master.R/G/B (ACEScg frames)
    bool operator==(const GenFillOptions&) const = default;
};

// The command line (after the Python): -m rudra.genfill.run --master ... --json.
QStringList genfill_arguments(const GenFillSetup& s, const GenFillOptions& o, const QString& master, const QString& out);

// RUDRA 1.1 (5 Nov 2026): prompt presets and a suggestion from the shot's clipped areas
// (rudra/genfill/prompts.py, no model). The command line after the Python, for one or more
// SDR frames, and its JSON read back.
// 1.2.6: `describe`: Florence-2 describes the shot and the first suggestion is made from it
// ("From this shot"; rudra.genfill.prompts --describe auto). Off for the quiet run at a preview's start.
QStringList genfill_suggest_arguments(const GenFillSetup& s, const GenFillOptions& o, const QStringList& frames,
                                      bool describe = false);
// 1.2.6 (readiness report, checklist item 7): Florence-2 from a folder, offline. The folder set
// as genfill/florence, else Florence-2-base beside the Wan folder (rudra.genfill.setup --florence
// or --florence-from puts it there), else Florence-2-base in the model download folder (Check this
// computer / File > Model packages, kind "florence"); "" when none holds a model (prompts.py then fetches
// florence-community/Florence-2-base itself). With a folder, Describe runs with HF_HUB_OFFLINE=1.
std::filesystem::path genfill_florence_dir(const GenFillSetup& s);
struct PromptSuggestion {
    QString id, label, text, region;   // region "highlight" or "shadow": the box it fills
    QString reason;                    // why it was suggested; empty for a plain preset
    bool cached = false;               // its embedding is in the prompt cache: no text model to load
};
struct PromptSuggestions {
    std::vector<PromptSuggestion> suggested, presets;
    double clipped_fraction = 0.0;
    QString describe_error;   // 1.2.6: why there is no "From this shot" (no model, no network the first time)
};
std::optional<PromptSuggestions> parse_prompt_suggestions(const QByteArray& json, QString* why = nullptr);

// A new folder beside the master: <master>_aifill, else _aifill_2, _3 ... (nothing replaced).
QString genfill_out_dir(const QString& master);

// 1.3 (23 Nov 2026): what is checked before an AI fill starts. A fill writes uncompressed float EXRs,
// about 21 bytes a pixel a frame (09V, 97 frames at 1920 x 1080: 4.2 GB; on 22 Nov it ran out of disk
// at frame 22), and takes about 8 s a frame plus 2 min to load (09V: 13 min), several times longer with
// the GPU shared (47 min seen). Disk short: not started. GPU busy: a warning, the fill still starts.
struct GenFillPreflight {
    bool ok = true;
    double need_gb = 0.0, free_gb = 0.0, minutes = 0.0;
    bool gpu_busy = false;
    QString text;   // one line for the status bar and the log
};
constexpr double kGenFillBytesPerPixel = 21.0;
constexpr double kGenFillSecPerFrame = 8.0;
// free_bytes < 0: unknown (not checked). gpu_util_pct / gpu_mem_mb < 0: unknown.
GenFillPreflight genfill_preflight(int frames, int width, int height, qint64 free_bytes, double sec_per_frame,
                                   int gpu_util_pct, int gpu_mem_mb);
// nvidia-smi's utilisation (%) and memory used (MiB) of the first GPU, or {-1, -1} (no NVIDIA GPU, no tool).
std::pair<int, int> genfill_gpu_load();
// 1.5 (PLAN_1_4_BATCH step 2): MiB other programs hold on the GPU, from nvidia-smi
// --query-compute-apps=pid,used_memory (csv, noheader, nounits) without the pids in `own`; entries
// whose memory is "[N/A]" (Windows WDDM) count 0. -1 when nothing could be read.
int gpu_other_mb_from(const QString& csv, const std::vector<qint64>& own);
// nvidia-smi's utilisation (%) and gpu_other_mb_from; {-1, -1} without the tool.
std::pair<int, int> gpu_load_of_others(const std::vector<qint64>& own);

// 1.2.6 (readiness report, checklist item 6): the AI fill's disclosure record, for a studio that
// must be told where generative AI was used. Built from the genfill.json a finished fill writes
// (rudra/genfill/run.py) and what the app knows: which fill (v3 clipped pixels only / v4.3 region
// re-render), the model and LoRA with its SHA-256, prompts, seed, steps, the route, the share
// generated per frame and over the render, the frames flagged or dropped. schema rudra_ai_disclosure_v1.
QJsonObject genfill_disclosure(const QJsonObject& genfill, const QString& route, const QString& app_version);
// Writes <fill out>/disclosure.json from <fill out>/genfill.json; its path, or "" (no genfill.json).
QString write_genfill_disclosure(const QString& fill_out, const QString& route);
// One line for the QC report and the status: "AI fill v3 (...): 0.26 % generated over 48 frames".
QString genfill_disclosure_line(const QJsonObject& disclosure);

// Every place the base model and the LoRA are looked for, in order (4 Nov 2026):
// beside the app, the repository, RUDRA_GENFILL_DIR, the model download folder,
// the Hugging Face caches (HF_HUB_CACHE, HF_HOME, ~/.cache/huggingface), then
// the training workstation's folders.
std::vector<std::filesystem::path> genfill_base_candidates(const std::filesystem::path& repo);
std::vector<std::filesystem::path> genfill_lora_candidates(const std::filesystem::path& repo);

// What the automatic setup (rudra/genfill/setup.py, 4 Nov 2026) runs with: the
// repository, its Python (the saved one, else the repo's .venv), and where the
// base model goes when none is found (the model download folder).
struct GenFillInstall {
    std::filesystem::path repo, python, base;
};
GenFillInstall genfill_install_plan();

// The AI fill's own Python (7 Nov 2026): "Set up automatically" on a computer with no Python for
// it runs genfill_bootstrap (.ps1 on Windows, .sh elsewhere: a package's python/ folder or the
// repository's scripts/), which puts uv, a private Python 3.12 and the fill's environment under
// genfill_bootstrap_root() (<AppLocalData>/genfill) and then rudra.genfill.setup. Nothing on the
// system changes. genfill_bootstrap_script is empty when neither has it.
std::filesystem::path genfill_bootstrap_root();
std::filesystem::path genfill_bootstrap_python();
std::filesystem::path genfill_bootstrap_script(const std::filesystem::path& repo);
// 1.3.2 (end-user report, 27 Nov 2026): everything "Set up automatically" printed, in a file the artist can
// send: <genfill_bootstrap_root()>/setup.log (the run before it beside it, setup.previous.log).
std::filesystem::path genfill_setup_log();
// 1.3.2: the first weight file a Wan2.1-VACE folder's own index files name that is not there, relative to the
// folder ("transformer/diffusion_pytorch_model-00002-of-00002.safetensors"); empty when every one is. A download
// that stopped has its small files, transformer/config.json among them, and was taken for the model.
QString genfill_wan_missing(const std::filesystem::path& base);

// The setup: the saved paths while they exist, else the first candidate that
// does (and it is saved); nullopt and `why` when a part is missing.
std::optional<GenFillSetup> genfill_setup(QString* why = nullptr);
// 1.2.7: what the card and a refused fill say when v4.3's model is not installed.
QString genfill_v4_missing_text();
// 7 Dec 2026: whether `why` (genfill_setup's) says that only RUDRA's own AI fill model is missing: the scripts, the
// Python and the base model are there (the setup checks them first). Check this computer, the Setup dialog and the
// refusal's words go by it; they looked for the words "no LoRA", which the setup stopped saying when v3 was retired.
bool genfill_only_model_missing(const QString& why);
// The setup a fill with these options runs with: genfill_setup(), and for the region re-render
// the v4 LoRA in place of v3's (QSettings genfill/loraV4, <root>/rudra_genfill_v4.safetensors,
// then the training workstation's run folder; only a file that is v4 by its SHA-256).
std::optional<GenFillSetup> genfill_setup_for(const GenFillOptions& o, QString* why = nullptr);
std::filesystem::path genfill_v4_lora();   // empty when none is found
// 1.3: the v5 LoRA (QSettings genfill/loraV5, <download root>/rudra_genfill_v5, <root>/rudra_genfill_v5.safetensors,
// the training workstation's run folder; only a file that is v5 by its SHA-256); empty when none is found.
std::filesystem::path genfill_v5_lora();
// 7 Dec 2026 (review row 58): the Setup dialog's LoRA field. A file that is the region fill's LoRA by its SHA-256 (v5,
// or v4.3) is saved where the setup looks for it (genfill/loraV5, genfill/loraV4); an empty field finds it
// automatically again. Any other file is not saved: the answer says why. Empty answer: saved.
QString genfill_save_lora(const QString& path);
// "v5" where the v5 LoRA is installed, else "v4.3": the region fill's name in the card and the frame line.
QString genfill_region_name();
// AI fill v4 (region re-render) is parked (13 Nov 2026: it passes 09V and the held-out clips, not a second
// shot). The app shows and runs it only with RUDRA_GENFILL_V4=1 set, for development.
bool genfill_v4_enabled();

class GenFillJob {
public:
    using Event = std::function<void(const QJsonObject&)>;
    using Finished = std::function<void(bool ok, const QJsonObject& last)>;

    explicit GenFillJob(QObject* parent);
    ~GenFillJob();
    GenFillJob(const GenFillJob&) = delete;
    GenFillJob& operator=(const GenFillJob&) = delete;

    // Starts it; false (and `why`) if one is running or it cannot start.
    bool start(const GenFillSetup& s, const GenFillOptions& o, const QString& master, const QString& out,
               Event event_cb, Finished finished_cb, QString* why = nullptr);
    void cancel();                 // asks it to stop at the next step (frames written so far stay); twice = kill
    bool running() const;
    QString out_dir() const { return out_; }

private:
    void on_stdout();
    void on_finished(int code);

    QObject* parent_;
    QProcess* proc_ = nullptr;
    JsonLines lines_;
    QString out_;
    QJsonObject last_;
    QString stderr_tail_;
    Event on_event_;
    Finished on_finished_;
    bool cancelled_ = false;
};

}  // namespace rudra::app
