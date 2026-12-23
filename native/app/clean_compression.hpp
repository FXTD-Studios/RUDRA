#pragma once
// RUDRA 1.3 (24 Nov 2026): Reconstruct > Clean compression. A JPEG still or an H.264/HEVC movie carries its
// codec's block grid and ringing, which the HDR expansion makes stronger. RUDRA measures the grid on a few
// frames, cleans it with ffmpeg's spp filter at the smallest strength that takes the grid down to a clean
// picture's (core/block_grid.hpp), and opens a cleaned copy (lossless FFV1 or PNG, in the app's cache) as the
// shot: the viewer, both routes, the AI fill and the QC report all read the same pictures. The original is not
// touched; the action again goes back to it. A sidecar beside the copy says what was done.
#include <QByteArray>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstdint>

#include <functional>
#include <optional>
#include <vector>

namespace rudra::app {

inline constexpr int kCleanQps[] = {0, 2, 4, 6, 8};   // spp's qp, tried in this order (0: none)
inline constexpr double kCleanTarget = 1.10;          // the block grid a clean frame shows, with a margin
inline constexpr int kCleanSamples = 5;               // frames measured across the shot

// "spp=quality=3:qp=4" (0: no filter).
QString clean_filter(int qp);
// ffmpeg's arguments for one measured frame: the frame at `seek_seconds` (a movie; < 0 for a still) cleaned at
// every kCleanQps strength, stacked top to bottom as 8-bit luma on stdout.
QStringList clean_probe_arguments(const QString& source, double seek_seconds);
// The block grid of each picture of such a stack (width x height each, `count` of them).
std::vector<double> clean_stack_grids(const QByteArray& raw, int width, int height, int count);
// 1.5 (4 Dec 2026, Ahmed: "users raise the exposure and the compression shows in the shadows"): the shadow clean.
// A codec spends the fewest bits in the darks, so a lifted shadow shows 8x8 blocks, flat plateaus (16-32 px in HEVC)
// and banding that the whole-frame block grid at normal exposure misses. The shadows are cleaned on their own: an
// edge-aware (bilateral) smoothing whose change is limited to a code or two (ffmpeg limitdiff: the codec's small
// steps go, edges and highlights stay, no halo), a gentle temporal pass (atadenoise) against the crawl, faded in by a
// soft mask of the source's luma (full in the darks, none above the mid-tones), and written at 10 bits (a movie) or
// 16 (a still) so the smoothed gradient survives being lifted again. Tuned on x264 CRF 28 / x265 CRF 30 copies of
// 10-bit masters, judged at +3 stops (docs/COMPRESSION_SHADOW_CLEAN_2026-12-04.md).
enum class ShadowClean { Off = 0, Light = 1, Standard = 2, Strong = 3 };
QString shadow_clean_id(ShadowClean s);                     // "off", "light", "standard", "strong"
QString shadow_clean_label(ShadowClean s);                  // "Off", "Light", ...
std::optional<ShadowClean> parse_shadow_clean(const QString& id);
// The block grid of the shadows as the user sees them lifted: 8-bit limited-range luma, the pixels under 25 % (above
// black), lifted +3 stops through a 2.4 gamma; steps across the 8-pixel edges over the steps elsewhere (1.00 clean).
double shadow_block_grid(const std::uint8_t* luma, int width, int height, std::ptrdiff_t stride);
// Auto: how hard the codec starved the picture. A movie by its bits per pixel (HEVC, AV1, VP9 count 1.5x, 10-bit 1.25x):
// 0.20 and up off, 0.06 light, 0.011 standard, under that strong; a mezzanine codec (ProRes, DNx, FFV1...) by its
// shadow grid only. A still by its block grid (1.05 light, 1.15 standard, 1.30 strong). A shadow grid of 1.15 or more
// raises it one step; 1.08 or more turns an Off into Light.
ShadowClean choose_shadow_clean(bool still, const QString& codec, double bits_per_pixel, int bit_depth, double whole_grid,
                                double shadow_grid);
// The filter graph of the copy ([0:v] in, [out] out): spp at `qp` over the whole picture (0: none), then the shadow
// clean at `level`. `chroma` is the source's subsampling ("420", "422", "444"); `out_format` the copy's pixel format.
QString clean_graph(int qp, ShadowClean level, const QString& chroma, const QString& out_format);
QString chroma_of(const QString& pix_fmt);                  // "420", "422" or "444" (RGB is 444)

// ffmpeg's arguments for the cleaned copy: a movie into FFV1 in Matroska (its own pixel format, colour tags, audio,
// timecode and rate kept), a still into an 8-bit PNG. 1.5: with a shadow clean, a movie is written at 10 bits in its
// own subsampling and a still as a 16-bit PNG.
QStringList clean_movie_arguments(const QString& source, const QString& out, int qp, ShadowClean level = ShadowClean::Off,
                                  const QString& pix_fmt = {});
QStringList clean_still_arguments(const QString& source, const QString& out, int qp, bool deep = false,
                                  ShadowClean level = ShadowClean::Off);
// 1.5 (3 Dec 2026): Clean skies checks a compressed shot as it opens (MainWindow::maybe_auto_clean_compression).
// The app tests turn that off (it measures with ffmpeg and may open a cleaned copy as the shot); one test turns it on.
void set_auto_clean_for_tests(bool on);
// 1.5 final: the dead pixel finder's "Watch for new ones on every import" default (on; the tests turn it off).
void set_dead_watch_default_for_tests(bool on);
bool dead_watch_default();
bool auto_clean_compression_enabled();

// 5 Dec 2026 (Ahmed: "could we make it better to remove full compression?"): the motion clean. A lossy movie is first
// cleaned in time (rudra/core/motion_clean.hpp): each frame averaged with two before and two after, moved onto it by
// block matching, each pixel only where they match. Every spatial filter tried moved web encodes further from their
// 10-bit masters (they cannot tell a codec's damage from fine detail); this moves them closer, in every tone, on every
// clip measured (docs/COMPRESSION_FULL_CLEAN_2026-12-05.md). Auto uses motion alone on eligible constant-rate
// movies. Manual shadow settings can request spatial processing as well. QSettings clean/motion is auto or off.
inline constexpr int kMotionCleanRadius = 2;
// Whether a movie is one the motion clean is for: a lossy codec (not a mezzanine one), YUV 4:2:0 or 4:2:2, 8 to 10 bits.
bool motion_clean_applies(const QString& codec, const QString& pix_fmt);
// The motion clean's match tolerance in codes (MotionCleanOptions::sigma) for the strength the shadow clean chose (3).
float motion_clean_sigma(ShadowClean level);
// The decode: the source (spp at `qp` first, 0: none) as raw yuv4XXp16le frames on stdout, every frame once.
QStringList clean_decode_arguments(const QString& source, int qp, const QString& chroma);
// The encode: raw yuv4XXp16le frames of width x height at `rate` on stdin, the shadow clean at `level`, into FFV1 10-bit
// at `out`, with the source's audio and metadata (its second input) and `colour` (-color_primaries ... as ffprobe named them).
QStringList clean_encode_arguments(const QString& source, const QString& out, int width, int height, const QString& rate,
                                   ShadowClean level, const QString& chroma, const QStringList& colour);
// The whole motion clean of a movie on this thread (the app runs it on a worker): decode | motion clean | encode.
// progress(frames done) after every frame; false from it stops. An empty string, or what went wrong (with the end of
// ffmpeg's own log from `log_dir`).
QString run_motion_clean(const QString& ffmpeg, const QStringList& decode, const QStringList& encode, int width, int height,
                         const QString& chroma, float sigma, const QString& log_dir, const std::function<bool(int)>& progress);

// The cleaned copies of `source` live here (the app's cache, one folder per source file and strength).
QString clean_cache_dir(const QString& source, int qp, ShadowClean level = ShadowClean::Off, bool motion = false);

struct CleanSidecar {
    QString original;        // the source as it came in (a movie, a still, or a folder of stills)
    QString filter;          // "spp=quality=3:qp=4"
    int qp = 0;
    double grid_before = 1.0, grid_after = 1.0;   // block_grid, the mean of the measured frames
    bool original_lossy = true;
    int frames = 0;
    QString made;            // ISO 8601
    ShadowClean shadows = ShadowClean::Off;   // 1.5: the shadow clean, and why that strength
    QString shadows_why;
    double shadow_grid_before = 1.0;
    int motion_radius = 0;                    // 5 Dec 2026: the motion clean's frames each side (0: none)
    double motion_sigma = 0.0;
    std::optional<bool> fill_lossy;            // highlight-fill policy on the original, independent of motion eligibility
};
// The sidecar of a cleaned copy: <movie or still>.rudra_clean.json, or rudra_clean.json in a folder of stills.
QString clean_sidecar_path(const QString& copy);
std::optional<CleanSidecar> read_clean_sidecar(const QString& copy);
bool write_clean_sidecar(const QString& copy, const CleanSidecar& s);

}  // namespace rudra::app
