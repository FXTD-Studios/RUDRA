// Phase 4 step 5: the encoder's command, argument for argument, against the
// command convert_video itself built (tools/emit_video_master_golden.py) for
// all five profiles, audio copy, AAC and none, CRF and preset, MKV and an
// upper-case .MOV; the spool of the Python run encodes with the native command
// when ffmpeg is on PATH; publishing never replaces a file.
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

#include "rudra/deliver/video_encode.hpp"
#include "rudra/deliver/guarded_encode.hpp"
#include "rudra/media/video_probe.hpp"
#include "rudra/platform/process.hpp"
#include "rudra/video/qc.hpp"

using namespace rudra;
using nlohmann::json;
namespace fs = std::filesystem;

namespace {
const fs::path kGolden = fs::path(RUDRA_GOLDEN_DIR);

json master_index() {
    std::ifstream f(kGolden / "video_master" / "index.json");
    std::stringstream ss;
    ss << f.rdbuf();
    return json::parse(ss.str());
}

VideoEncodeRequest request_of(const json& r) {
    VideoEncodeRequest q;
    q.format = r["format"].get<std::string>();
    q.preset = r["preset"].get<std::string>();
    q.crf = r["crf"].get<int>();
    q.audio = r["audio"].get<std::string>();
    q.peak_nits = r["peak_nits"].get<double>();
    q.min_nits = r["min_nits"].get<double>();
    q.alpha = r["alpha"].get<bool>();
    return q;
}

VideoClock clock_of(const json& c) {
    return VideoClock{c["fps"].get<std::string>(), c["frames"].get<int>(), c["start"].get<double>(),
                      c["duration"].get<double>(), c["tolerance"].get<double>()};
}
}  // namespace

TEST(VideoEncode, Qp1OverridesRateControlOnlyForHevc) {
    VideoEncodeRequest q;
    q.hevc_qp1 = true;
    const VideoClock clk{"24", 96, 0., 4., .0015};
    for (const auto* fmt : {"hdr10", "hlg"}) {
        q.format = fmt;
        if (q.format == "hdr10") q.hdr10plus = "dynamic.json";
        else q.hdr10plus.reset();
        auto cmd = encode_command("ffmpeg", q, clk, "spool", "src", "dst.mp4", 950, 230);
        ASSERT_TRUE(cmd);
        EXPECT_EQ(std::count(cmd->begin(), cmd->end(), "-crf"), 0);
        EXPECT_EQ(std::count(cmd->begin(), cmd->end(), "slow"), 1);
        const auto it = std::find(cmd->begin(), cmd->end(), "-x265-params");
        ASSERT_NE(it, cmd->end());
        ASSERT_NE(it+1, cmd->end());
        EXPECT_TRUE((it+1)->ends_with(":qp=1:psy-rd=0:psy-rdoq=0"));
        EXPECT_EQ((it+1)->find("dhdr10-info=dynamic.json") != std::string::npos, q.format == "hdr10");
        EXPECT_EQ((it+1)->find("max-cll=950,230") != std::string::npos, q.format == "hdr10");
    }
    q.format = "ffv1rgb16";
    EXPECT_FALSE(encode_command("ffmpeg", q, clk, "spool", "src", "dst.mkv", 950, 230));
}

TEST(VideoEncode, CommandIsThePythons) {
    const json idx = master_index();
    ASSERT_GE(idx["runs"].size(), 10u);
    for (const auto& r : idx["runs"]) {
        SCOPED_TRACE(r["name"].get<std::string>());
        const std::string suffix = r["suffix"].get<std::string>();
        auto cmd = encode_command("ffmpeg", request_of(r["request"]), clock_of(r["clock"]), "SPOOL",
                                  r["clip"].get<std::string>(), "OUTPUT" + suffix, r["max_cll"].get<int>(),
                                  r["max_fall"].get<int>());
        ASSERT_TRUE(cmd) << cmd.error().message;
        for (auto& a : *cmd)
            if (a == (fs::path("SPOOL") / "%08d.png").string()) a = "SPOOL/%08d.png";
        EXPECT_EQ(json(*cmd), r["command"]);
    }
    EXPECT_EQ(mastering_display(1000, 0.005), "G(8500,39850)B(6550,2300)R(35400,14600)WP(15635,16450)L(10000000,50)");
    EXPECT_EQ(mastering_display(1000, 0.00005), "G(8500,39850)B(6550,2300)R(35400,14600)WP(15635,16450)L(10000000,0)");   // 0.5 rounds to even
    VideoEncodeRequest bad;
    bad.format = "av1";
    EXPECT_FALSE(encode_command("ffmpeg", bad, {}, "s", "i", "o.mp4", 1, 1).ok());
}

TEST(VideoEncode, ThePythonsSpoolEncodesWithTheNativeCommand) {
    auto ffmpeg = find_executable("ffmpeg");
    if (!ffmpeg || !find_executable("ffprobe")) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    const json idx = master_index();
    for (const char* name : {"hdr10", "hlg", "prores4444_alpha"}) {
        SCOPED_TRACE(name);
        const json* run = nullptr;
        for (const auto& r : idx["runs"])
            if (r["name"] == name) run = &r;
        ASSERT_NE(run, nullptr);
        const fs::path work = fs::temp_directory_path() / (std::string("rudra-encode-test-") + name);
        fs::remove_all(work);
        fs::create_directories(work / "spool");
        for (int i = 0; i < (*run)["clock"]["frames"].get<int>(); ++i) {
            char n[32];
            std::snprintf(n, sizeof n, "%08d.png", i);
            fs::copy_file(kGolden / "video_master" / "spool" / (std::string(name) + "_" + n), work / "spool" / n);
        }
        auto staging = StagingDir::create(work, "rudra-master-");
        ASSERT_TRUE(staging);
        const std::string suffix = (*run)["suffix"].get<std::string>();
        const fs::path staged = staging->path() / ("master" + suffix);
        auto cmd = encode_command(ffmpeg->string(), request_of((*run)["request"]), clock_of((*run)["clock"]),
                                  work / "spool", kGolden / "video" / "clips" / (*run)["clip"].get<std::string>(),
                                  staged, (*run)["max_cll"].get<int>(), (*run)["max_fall"].get<int>());
        ASSERT_TRUE(cmd);
        auto ran = run_tool(*cmd);
        ASSERT_TRUE(ran) << ran.error().message;
        auto probe = probe_video(staged);
        ASSERT_TRUE(probe) << probe.error().message;
        ASSERT_EQ(probe->video_streams.size(), 1u);
        EXPECT_EQ(probe->frames.size(), std::size_t((*run)["clock"]["frames"].get<int>()));
        EXPECT_EQ(probe->video_streams[0].codec_name, std::string(name) == std::string("prores4444_alpha") ? "prores" : "hevc");
        EXPECT_EQ(probe->video_streams[0].color_transfer.value_or(""), std::string(name) == std::string("hlg") ? "arib-std-b67" : "smpte2084");
        { std::ofstream(staging->path() / "master.json") << "{}"; }
        EXPECT_TRUE(publish_video(staged, staging->path() / "master.json", work / ("out" + suffix), work / "out.json").ok());
        EXPECT_TRUE(fs::exists(work / ("out" + suffix)));
        const fs::path kept = staging->path();
        { auto moved = std::move(*staging); }
        EXPECT_FALSE(fs::exists(kept));   // the staging folder goes with its owner
        fs::remove_all(work);
    }
}

TEST(VideoEncode, PublishingNeverReplaces) {
    const fs::path work = fs::temp_directory_path() / "rudra-publish-test";
    fs::remove_all(work);
    fs::create_directories(work);
    { std::ofstream(work / "staged.mp4") << "new"; }
    { std::ofstream(work / "staged.json") << "{}"; }
    { std::ofstream(work / "out.mp4") << "old"; }
    auto r = publish_video(work / "staged.mp4", work / "staged.json", work / "out.mp4", work / "out.mp4.json");
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().message, "Output appeared during processing; refusing overwrite");
    {
        // Closed before the remove below: Windows refuses to delete an open file.
        std::ifstream in(work / "out.mp4");
        std::string s;
        in >> s;
        EXPECT_EQ(s, "old");
    }
    fs::remove(work / "out.mp4");
    { std::ofstream(work / "out.mp4.json") << "{}"; }
    EXPECT_FALSE(publish_video(work / "staged.mp4", work / "staged.json", work / "out.mp4", work / "out.mp4.json").ok());
    EXPECT_FALSE(fs::exists(work / "out.mp4"));
    fs::remove_all(work);
}

TEST(VideoEncode, Ffv1MoviePreservesEveryRgb16CodeAndPassesQc) {
    if (!find_executable("ffmpeg") || !find_executable("ffprobe")) GTEST_SKIP();
    auto work = StagingDir::create(fs::temp_directory_path(), "rudra-ffv1-movie-");
    ASSERT_TRUE(work);
    const auto root = work->path();
    fs::create_directory(root / "spool");
    std::string codes;
    for (int i = 0; i < 64 * 32 * 3; ++i) {
        const unsigned value = (i * 103 + 17) % 65536;
        codes.push_back(char(value & 255));
        codes.push_back(char(value >> 8));
    }
    { std::ofstream f(root / "ramp.raw", std::ios::binary); f.write(codes.data(), codes.size()); }
    auto png = run_tool({"ffmpeg", "-v", "error", "-f", "rawvideo", "-pixel_format", "rgb48le",
        "-video_size", "64x32", "-i", (root / "ramp.raw").string(), "-frames:v", "1",
        (root / "spool/00000000.png").string()});
    ASSERT_TRUE(png) << png.error().message;
    fs::copy_file(root / "spool/00000000.png", root / "spool/00000001.png");
    VideoEncodeRequest request;
    request.format = "ffv1rgb16";
    request.audio = "none";
    VideoClock clock{"24/1", 2, 0, 2.0 / 24, 0.001};
    const auto source = root / "spool/00000000.png";
    const auto output = root / "master.mkv";
    auto command = encode_command("ffmpeg", request, clock, root / "spool", source, output, 1000, 100);
    ASSERT_TRUE(command);
    auto encoded = run_tool(*command);
    ASSERT_TRUE(encoded) << encoded.error().message;
    auto probe = probe_video(source);
    ASSERT_TRUE(probe);
    VideoQcRequest qc;
    qc.format = request.format;
    qc.audio_mode = "none";
    auto checked = run_quality_check(probe->streams_json, clock, output, qc);
    ASSERT_TRUE(checked) << checked.error().message;
    auto decoded = run_tool({"ffmpeg", "-v", "error", "-i", output.string(), "-f", "rawvideo",
        "-pix_fmt", "rgb48le", (root / "decoded.raw").string()});
    ASSERT_TRUE(decoded);
    std::ifstream f(root / "decoded.raw", std::ios::binary);
    const std::string actual{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
    EXPECT_EQ(actual, codes + codes);
    f.close();
    EXPECT_FALSE(encode_command("ffmpeg", request, clock, root, source, root / "bad.mp4", 1, 1));
    request.alpha = true;
    EXPECT_FALSE(encode_command("ffmpeg", request, clock, root, source, output, 1, 1));
}

// Native only (27 Oct 2026): a movie's 16-bit uncompressed RGB QuickTime master.
TEST(VideoEncode, SixteenBitRgbMovIsRawRgb48InAMov) {
    VideoEncodeRequest r;
    r.format = "rgb16mov";
    r.audio = "none";
    const VideoClock clock{"24/1", 2, 0, 2.0 / 24, 0.001};
    auto cmd = encode_command("ffmpeg", r, clock, "spool", "in.mov", "out.mov", 1000, 100);
    ASSERT_TRUE(cmd) << cmd.error().message;
    std::string all;
    for (const auto& a : *cmd) all += a + " ";
    EXPECT_NE(all.find("-c:v rawvideo -pix_fmt rgb48be"), std::string::npos) << all;
    EXPECT_NE(all.find("format=rgb48be,setparams=range=full"), std::string::npos) << all;
    EXPECT_NE(all.find("-colorspace rgb -color_range pc"), std::string::npos) << all;
    EXPECT_EQ(all.find("x265"), std::string::npos);
    EXPECT_FALSE(encode_command("ffmpeg", r, clock, "spool", "in.mov", "out.mp4", 1, 1));   // MOV only
    r.alpha = true;
    EXPECT_FALSE(encode_command("ffmpeg", r, clock, "spool", "in.mov", "out.mov", 1, 1));
}

TEST(VideoEncode, TheMasteringDisplayCanBeP3D65) {
    // Review 28 Oct: most HDR10 specs name a P3-D65 mastering display.
    ASSERT_TRUE(set_mastering_display_primaries("p3d65"));
    EXPECT_EQ(mastering_display(1000, 0.0001), "G(13250,34500)B(7500,3000)R(34000,16000)WP(15635,16450)L(10000000,1)");
    EXPECT_FALSE(set_mastering_display_primaries("dci"));
    ASSERT_TRUE(set_mastering_display_primaries("rec2020"));   // back to the Python's for the other tests
    EXPECT_EQ(mastering_display_primaries(), "rec2020");
}

TEST(VideoEncode, FineMatrixRequiresConsistentlyDarkUhdHlg) {
    using rudra::g03::dark_matrix;
    EXPECT_TRUE(dark_matrix(true, 3840, 5));
    EXPECT_FALSE(dark_matrix(true, 3840, 6));
    EXPECT_FALSE(dark_matrix(true, 3840, 0));
    EXPECT_FALSE(dark_matrix(false, 3840, 3));
    EXPECT_FALSE(dark_matrix(true, 1920, 3));
}
