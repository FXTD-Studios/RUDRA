// The app's movie export (10 Oct 2026): a movie through the EXR master's
// chain with the app's settings, analytic (no model, no package) or with the
// model. Here the analytic half, which needs ffmpeg and no package: the
// export runs with no model at all, says so in its report, carries the grade
// (a Region EV push moves the measured light) and runs from a queue whose
// checkpoint is the settings file.
#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

#include "rudra/deliver/queue.hpp"
#include "rudra/platform/process.hpp"
#include "rudra/video/convert.hpp"
#include "rudra/video/queue_runner.hpp"

using namespace rudra;
namespace fs = std::filesystem;

namespace {

const fs::path kClip = fs::path(RUDRA_GOLDEN_DIR) / "video" / "clips" / "h264_709.mp4";

bool have_ffmpeg() { return find_executable("ffmpeg") && find_executable("ffprobe"); }

fs::path fresh(const std::string& name) {
    const fs::path d = fs::temp_directory_path() / ("rudra-video-graded-" + name);
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

nlohmann::json read_json(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return nlohmann::json::parse(f);
}

MasterRequest analytic(double ev) {
    MasterRequest q;
    q.analytic = true;
    q.regions = {{"mids", 1.0, 400.0, ev}};
    q.region_softness_stops = 0.5;
    return q;
}

}  // namespace

TEST(VideoGraded, AStoredGradePreservesExplicitFalseAndUnknown) {
    auto saved = video_grade_json(analytic(0.0));
    auto grade = video_grade_from_json(saved, "no-probe-needed.mp4");
    ASSERT_TRUE(grade);
    EXPECT_FALSE(grade->lossy_source);
    EXPECT_EQ(grade->source_curve, "unknown");
    EXPECT_FALSE(video_grade_from_json("{", kClip));
    EXPECT_FALSE(video_grade_from_json(R"({"lossy_source":"false"})", kClip));
    EXPECT_FALSE(video_grade_from_json(R"({"rudra_project":1})", kClip));
}

TEST(VideoGraded, AnAnalyticExportRunsNoModelAndCarriesTheGrade) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    const fs::path dir = fresh("analytic");
    std::optional<double> fall_flat, fall_push;
    for (double ev : {0.0, 1.0}) {
        VideoConvertArgs a;
        a.input = kClip;
        a.output = dir / (ev == 0.0 ? "flat.mp4" : "push.mp4");
        a.format = "hdr10";
        a.audio = "none";
        a.preset = "ultrafast";
        a.grade = analytic(ev);
        auto r = convert_video(a, nullptr, nullptr);
        ASSERT_TRUE(r) << r.error().message << " " << r.error().detail;
        ASSERT_TRUE(fs::exists(r->output));
        const auto rep = read_json(r->sidecar);
        EXPECT_EQ(rep["reconstruction"], "analytic (no model)");
        EXPECT_EQ(rep["encoder_input_precision_bits"], 10);
        EXPECT_TRUE(rep["checkpoint"].is_null());
        EXPECT_EQ(rep["recovery_mode"], "all");
        EXPECT_TRUE(rep.contains("qc"));
        (ev == 0.0 ? fall_flat : fall_push) = rep["max_fall"].get<double>();
    }
    // +1 EV on 1 to 400 nits: the frame average rises.
    ASSERT_TRUE(fall_flat && fall_push);
    EXPECT_GT(*fall_push, *fall_flat * 1.3) << *fall_flat << " -> " << *fall_push;
}

TEST(VideoGraded, RgbMasterReportsActualEncoderInputPrecision) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    const fs::path dir = fresh("precision");
    for (const std::string format : {"ffv1rgb16", "rgb16mov"}) {
        VideoConvertArgs a;
        a.input = kClip;
        a.output = dir / (format == "ffv1rgb16" ? "master.mkv" : "master.mov");
        a.format = format;
        a.audio = "none";
        a.grade = analytic(0.0);
        auto r = convert_video(a, nullptr, nullptr);
        ASSERT_TRUE(r) << r.error().message << " " << r.error().detail;
        const auto rep = read_json(r->sidecar);
        EXPECT_EQ(rep["encoder_input_precision_bits"], 16);
        auto probe = run_tool({"ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                               "stream=pix_fmt", "-of", "json", r->output.string()});
        ASSERT_TRUE(probe) << probe.error().message;
        EXPECT_EQ(nlohmann::json::parse(*probe)["streams"][0]["pix_fmt"],
                  format == "ffv1rgb16" ? "gbrp16le" : "rgb48be");
    }
}

// 5 Dec 2026: the shot's dead pixel fix reached the viewer and the EXR masters only; the movie export decodes the
// source itself and brought the pixel back. It travels in the grade now.
TEST(VideoGraded, AMovieExportTakesTheShotsDeadPixelsOut) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    const fs::path dir = fresh("dead-pixels");
    const fs::path src = dir / "hot.mkv";   // grey, a hot pixel at (40, 30), lossless 4:4:4
    auto made = run_process({find_executable("ffmpeg")->string(), "-v", "error", "-y", "-f", "lavfi", "-i",
                             "color=c=0x606060:s=128x96:d=0.25:r=24,format=rgb24,"
                             "geq=r='if(eq(X\\,40)*eq(Y\\,30)\\,255\\,96)':g='if(eq(X\\,40)*eq(Y\\,30)\\,255\\,96)':"
                             "b='if(eq(X\\,40)*eq(Y\\,30)\\,255\\,96)',format=yuv444p,"
                             // 6 Dec 2026: newer ffmpeg (Windows' 7.x/8.x) takes the colour tags from the frames, which the
                             // filters leave unset, so -color_trc alone wrote none and the export refused the movie
                             "setparams=color_primaries=bt709:color_trc=bt709:colorspace=bt709:range=tv",
                             "-c:v", "ffv1", "-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709",
                             "-color_range", "tv", src.string()});
    ASSERT_TRUE(made && made->exit_code == 0) << (made ? made->err : made.error().message);
    auto centre_over_side = [&](bool fix) -> double {
        VideoConvertArgs a;
        a.input = src;
        // the source's colour said outright too (what this test checks is the dead pixel, not how tags are read)
        a.input_transfer = "rec709", a.input_primaries = "rec709", a.input_matrix = "bt709", a.input_range = "limited";
        a.output = dir / (fix ? "fixed.mov" : "plain.mov");
        a.format = "prores4444";
        a.audio = "none";
        a.grade = analytic(0.0);
        if (fix) {
            DeadPixel d;
            d.x = 40, d.y = 30;
            a.grade->dead_pixels = {d};
            a.grade->dead_pixels_width = 128, a.grade->dead_pixels_height = 96;
        }
        auto r = convert_video(a, nullptr, nullptr);
        if (!r) {
            ADD_FAILURE() << r.error().message << " " << r.error().detail;
            return 0.0;
        }
        auto px = run_process({find_executable("ffmpeg")->string(), "-v", "error", "-i", r->output.string(), "-frames:v", "1",
                               "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"});
        if (!px || px->out.size() < std::size_t(128 * 96 * 6)) {
            ADD_FAILURE() << "the export could not be read";
            return 0.0;
        }
        auto at = [&](int x, int y) {
            const auto* p = reinterpret_cast<const std::uint16_t*>(px->out.data()) + (std::size_t(y) * 128 + x) * 3;
            return double(p[0]) + p[1] + p[2];
        };
        return at(40, 30) / std::max(1.0, at(46, 30));
    };
    const double plain = centre_over_side(false), fixed = centre_over_side(true);
    EXPECT_GT(plain, 1.5) << "the hot pixel shows in the export without the fix";
    EXPECT_NEAR(fixed, 1.0, 0.05) << "and is gone with it";
}

TEST(VideoGraded, TheModelPathRefusesWithoutAModel) {
    VideoConvertArgs a;
    a.input = kClip;
    a.output = fresh("refuse") / "x.mp4";
    MasterRequest q;   // not analytic
    a.grade = q;
    auto r = convert_video(a, nullptr, nullptr);
    ASSERT_FALSE(r);
    EXPECT_NE(r.error().message.find("no model package"), std::string::npos) << r.error().message;
}

TEST(VideoGraded, AnAnalyticQueueNeedsNoPackage) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    const fs::path dir = fresh("queue");
    const fs::path settings = dir / "out.mp4.settings.json";
    std::ofstream(settings) << master_request_json(analytic(0.5));
    const fs::path queue = dir / "export.queue.json";
    std::ofstream(queue) << nlohmann::json{
        {"version", 1},
        {"defaults", {{"checkpoint", settings.string()}}},
        {"jobs", {{{"input", kClip.string()}, {"output", (dir / "out.mp4").string()},
                   {"options", {{"format", "hlg"}, {"audio", "none"}, {"preset", "ultrafast"},
                                {"grade", settings.string()}}}}}}}.dump(2);
    VideoQueueOptions o;   // no package, no roots
    auto r = run_video_queue(queue, false, o);
    ASSERT_TRUE(r) << r.error().message << " " << r.error().detail;
    EXPECT_EQ(*r, 0);
    ASSERT_TRUE(fs::exists(dir / "out.mp4"));
    const auto rep = read_json(dir / "out.mp4.json");
    EXPECT_EQ(rep["reconstruction"], "analytic (no model)");
    EXPECT_EQ(rep["grade_file"], fs::weakly_canonical(settings).string());
    EXPECT_EQ(rep["source_curve"], "bt1886");
    EXPECT_EQ(rep["lossy_source"], true);
}

// Temporal consistency (10 Oct 2026): the anchor's hold is a median and moves
// with the content near the knee, so a grainy clip pumps frame to frame with
// it. Held across the shot, the HDR's exposure follows the source's closer:
// the report's flicker measure (EV the HDR moved beyond the source) drops.
TEST(VideoGraded, TheShotHoldSteadiesTheAnchor) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    const fs::path dir = fresh("steady");
    // A second of a moving test pattern with grain, 24 fps, Rec.709.
    const fs::path clip = dir / "grain.mp4";
    auto made = run_process({find_executable("ffmpeg")->string(), "-v", "error", "-nostdin", "-f", "lavfi", "-i",
                             "testsrc2=size=320x180:rate=24:duration=1,noise=alls=12:allf=t,format=yuv420p,setparams=color_primaries=bt709:color_trc=bt709:colorspace=bt709:range=limited",
                             "-c:v", "libx264", "-crf", "18", "-color_primaries", "bt709", "-color_trc", "bt709",
                             "-colorspace", "bt709", clip.string()});
    ASSERT_TRUE(made && fs::exists(clip)) << "this ffmpeg cannot make the test clip (libx264)";
    std::vector<double> flicker;
    for (double seconds : {0.0, 0.25}) {
        VideoConvertArgs a;
        a.input = clip;
        a.output = dir / (seconds == 0.0 ? "off.mp4" : "held.mp4");
        a.audio = "none";
        a.preset = "ultrafast";
        a.temporal_smoothing = seconds;
        MasterRequest q;
        q.analytic = true;
        q.anchor = true;
        a.grade = q;
        auto r = convert_video(a, nullptr, nullptr);
        ASSERT_TRUE(r) << r.error().message << " " << r.error().detail;
        const auto rep = read_json(r->sidecar);
        EXPECT_EQ(rep["temporal_smoothing"].get<double>(), seconds);
        const auto& t = rep["temporal"];
        EXPECT_NEAR(t["retention"].get<double>(), seconds == 0.0 ? 0.0 : std::exp(-1.0 / (24.0 * 0.25)), 1e-12);
        EXPECT_GT(t["frames_scored"].get<int>(), 10);
        flicker.push_back(t["flicker_ev_mean"].get<double>());
        std::cout << "[ steady ] " << seconds << " s: flicker " << t.dump() << "\n";
    }
    EXPECT_LT(flicker[1], flicker[0] * 0.7) << flicker[0] << " -> " << flicker[1];
}

// The static hold (10 Oct 2026): on a still shot with grain, the HDR's gain
// over the source is held where the source is still, so the frame-to-frame
// change the expansion adds (the local flicker) drops; off, every frame is its
// own.
TEST(VideoGraded, TheStaticHoldSteadiesAStillShot) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    const fs::path dir = fresh("static");
    const std::string ffmpeg = find_executable("ffmpeg")->string();
    const fs::path still = dir / "still.png", clip = dir / "still.mp4";
    // A grey ramp (nothing clipped or crushed: those are never held) with
    // grain, a second of it at 24 fps.
    auto png = run_process({ffmpeg, "-v", "error", "-nostdin", "-f", "lavfi", "-i",
                            "nullsrc=size=320x180,format=gray,geq=lum='40+200*X/W'", "-frames:v", "1", still.string()});
    auto made = run_process({ffmpeg, "-v", "error", "-nostdin", "-loop", "1", "-i", still.string(), "-vf",
                             "fps=24,format=yuv420p,noise=alls=3:allf=t,setparams=color_primaries=bt709:color_trc=bt709:colorspace=bt709:range=limited", "-t", "1", "-c:v", "libx264", "-crf", "23",
                             "-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", clip.string()});
    ASSERT_TRUE(png && made && fs::exists(clip)) << "this ffmpeg cannot make the test clip (libx264)";
    std::vector<double> local;
    for (const char* mode : {"off", "on"}) {
        VideoConvertArgs a;
        a.input = clip;
        a.output = dir / (std::string(mode) + ".mp4");
        a.audio = "none";
        a.preset = "ultrafast";
        a.static_hold = mode;
        MasterRequest q;
        q.analytic = true;
        a.grade = q;
        auto r = convert_video(a, nullptr, nullptr);
        ASSERT_TRUE(r) << r.error().message << " " << r.error().detail;
        const auto rep = read_json(r->sidecar);
        EXPECT_EQ(rep["static_hold"], mode);
        EXPECT_EQ(rep["temporal"]["static_hold"], mode);
        local.push_back(rep["temporal"]["local_flicker_ev_mean"].get<double>());
        local.push_back(rep["temporal"]["local_flicker_ev_max"].get<double>());
        std::cout << "[ static ] " << mode << ": " << rep["temporal"].dump() << "\n";
    }
    // (off mean, off max, on mean, on max): the worst frame most of all.
    EXPECT_LT(local[2], local[0] * 0.85) << local[0] << " -> " << local[2];
    EXPECT_LT(local[3], local[1] * 0.5) << local[1] << " -> " << local[3];
}

// Dynamic HDR metadata (10 Oct 2026): an HDR10 export writes the HDR10+, Dolby
// Vision generate and analysis files beside the master, per shot; with an x265
// that can write HDR10+ the master carries it (checked by QC), otherwise the
// report says why and the file is there for hdr10plus_tool. HLG has none.
TEST(VideoGraded, AnHdr10ExportCarriesItsDynamicMetadata) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    const fs::path dir = fresh("dynamic");
    const bool capable = hdr10plus_capable(*find_executable("ffmpeg"));
    for (const char* format : {"hdr10", "hlg"}) {
        VideoConvertArgs a;
        a.input = kClip;
        a.output = dir / (std::string(format) + ".mp4");
        a.format = format;
        a.audio = "none";
        a.preset = "ultrafast";
        MasterRequest q;
        q.analytic = true;
        a.grade = q;
        auto r = convert_video(a, nullptr, nullptr);
        ASSERT_TRUE(r) << r.error().message << " " << r.error().detail;
        const auto rep = read_json(r->sidecar);
        EXPECT_EQ(rep["dynamic_metadata"], "on");
        if (std::string(format) == "hlg") {
            EXPECT_TRUE(rep["hdr_metadata"].is_null());
            EXPECT_FALSE(fs::exists(dir / "hlg.mp4_hdr10plus.json"));
            continue;
        }
        const auto& hm = rep["hdr_metadata"];
        EXPECT_GE(hm["shots"].get<int>(), 1);
        for (const char* name : {"hdr10.mp4_hdr10plus.json", "hdr10.mp4_dovi_generate.json", "hdr10.mp4_hdr_analysis.json",
                                 "hdr10.mp4_hdr10plus_scenes.json"})
            EXPECT_TRUE(fs::exists(dir / name)) << name;
        const auto h10 = read_json(dir / "hdr10.mp4_hdr10plus.json");
        EXPECT_EQ(h10["SceneInfo"].size(), rep["frames"].size());   // one entry per frame
        const auto dovi = read_json(dir / "hdr10.mp4_dovi_generate.json");
        EXPECT_TRUE(dovi["shots"][0]["metadata_blocks"][0].contains("Level1"));
        EXPECT_EQ(hm["hdr10plus"]["embedded"].get<bool>(), capable);
        if (capable) {
            EXPECT_TRUE(rep["qc"]["hdr10plus"]["passed"].get<bool>());
            const auto& cmd = rep["encode_command"];
            bool named = false;
            for (const auto& s : cmd) named = named || s.get<std::string>().find("dhdr10-info=") != std::string::npos;
            EXPECT_TRUE(named);
        } else {
            EXPECT_FALSE(hm["hdr10plus"]["reason"].is_null());
        }
        std::cout << "[ dynamic ] HDR10+ " << (capable ? "embedded" : "beside the master") << "\n";
    }
    // Metadata already there under an export's names refuses it before any work.
    std::ofstream(dir / "again.mp4_dovi_generate.json") << "{}";
    VideoConvertArgs again;
    again.input = kClip;
    again.output = dir / "again.mp4";
    again.format = "hdr10";
    MasterRequest q;
    q.analytic = true;
    again.grade = q;
    auto refused = convert_video(again, nullptr, nullptr);
    ASSERT_FALSE(refused);
    EXPECT_EQ(refused.error().message, "Refusing to overwrite source/output/sidecar");
}
