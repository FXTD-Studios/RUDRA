// Phase 4 step 8: a finished sequence to one file, against rudra/delivery/video.py
// encode_sequence and `rudra deliver` (tools/emit_sequence_encode_golden.py):
// the 16-bit codes for every target from three primaries with and without the
// shoulder, the ffmpeg command, and live, the file's tags read back and the
// deliver report byte for byte.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

#include "rudra/core/measure.hpp"
#include "rudra/deliver/sequence_encode.hpp"
#include "rudra/platform/npy.hpp"
#include "rudra/platform/process.hpp"

using namespace rudra;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {
const fs::path kDir = fs::path(RUDRA_GOLDEN_DIR) / "sequence_encode";

json index() {
    std::ifstream f(kDir / "index.json");
    std::stringstream ss;
    ss << f.rdbuf();
    return json::parse(ss.str());
}

Primaries primaries_of(const std::string& s) {
    return s == "rec709" ? Primaries::Rec709 : s == "p3d65" ? Primaries::P3D65 : Primaries::Rec2020;
}

// A ProRes MOV states its colour twice: in every frame header (what Resolve
// and FCP read, and what RUDRA checks) and in the container's colr atom (what
// ffprobe reports). Whether the atom can carry BT.2020 and PQ depends on the
// ffmpeg build: 6.1 (Homebrew's ffmpeg@6, Ubuntu 24.04) writes them; the 2025
// gyan.dev builds leave them unspecified, ffprobe says "unknown", and RUDRA
// adds a note. The goldens are recorded on one build (index.json "ffmpeg"), so
// for ProRes either form is right and the frame headers are what must match.
// macOS CI failed on exactly this after the goldens were re-recorded on Windows
// (PR #29, 9 Oct 2026).
const char* const kCompleteProres[][2] = {
    {"color_primaries", "bt2020"}, {"color_transfer", "smpte2084"}, {"color_space", "bt2020nc"}};

bool is_prores(const std::string& target) { return target.rfind("prores", 0) == 0; }

template <class Tags>
bool complete_prores_tags(const Tags& tags) {
    for (const auto& [key, want] : kCompleteProres) {
        bool found = false;
        for (const auto& [k, v] : tags)
            if (k == key) found = v == want;
        if (!found) return false;
    }
    return true;
}

// The golden deliver report with its ProRes colour_tags as a build that
// writes a complete colr atom reports them.
std::string with_complete_colour_tags(std::string report) {
    const auto at = report.find("\"colour_tags\"");
    if (at == std::string::npos) return report;
    const auto end = report.find('}', at);
    std::string block = report.substr(at, end - at);
    for (const auto& [key, want] : kCompleteProres) {
        const std::string from = std::string("\"") + key + "\": \"unknown\"";
        if (const auto i = block.find(from); i != std::string::npos)
            block.replace(i, from.size(), std::string("\"") + key + "\": \"" + want + "\"");
    }
    return report.substr(0, at) + block + report.substr(end);
}
}  // namespace

TEST(SequenceEncode, FrameCodesAreThePythons) {
    const json idx = index();
    for (const auto& c : idx["codes"]) {
        SCOPED_TRACE(c["codes"].get<std::string>());
        auto frame = load_linear_frame(kDir / c["input"].get<std::string>(), c["nits_scale"].get<double>());
        ASSERT_TRUE(frame);
        const SequenceTarget* t = find_sequence_target(c["target"].get<std::string>());
        ASSERT_NE(t, nullptr);
        auto got = encode_sequence_frame(*frame, *t, c["peak_nits"].get<double>(),
                                         primaries_of(c["source_space"].get<std::string>()), c["shoulder"].get<bool>());
        ASSERT_TRUE(got);
        auto want = read_npy(kDir / c["codes"].get<std::string>());
        ASSERT_TRUE(want);
        ASSERT_EQ(want->data.size(), got->size());
        int worst = 0;
        std::size_t off = 0;
        for (std::size_t i = 0; i < got->size(); ++i) {
            const int d = std::abs(int((*got)[i]) - int(want->data[i]));
            worst = std::max(worst, d);
            off += d != 0;
        }
        // numpy's SIMD power (PQ, float32; step 4) and log (HLG, float64) are not
        // correctly rounded; libm's are: a code lands one either side of a rounding
        // boundary now and then, never more.
        EXPECT_LE(worst, 1);
        EXPECT_LE(double(off), 0.05 * double(got->size()));
    }
}

TEST(SequenceEncode, Ffv1RetainsRgb16CodesAndHdrTags) {
    if (!find_executable("ffmpeg") || !find_executable("ffprobe")) GTEST_SKIP();
    const auto* target = find_sequence_target("ffv1rgb16");
    ASSERT_NE(target, nullptr);
    NitsFrame frame(32, 64);
    for (int c = 0; c < 3; ++c)
        for (std::size_t i = 0; i < frame.plane_size(); ++i)
            frame.plane(c)[i] = 10000.0 * ((i * (c + 1)) % frame.plane_size()) / (frame.plane_size() - 1);
    auto expected = encode_sequence_frame(frame, *target, 10000, Primaries::Rec2020, false, PeakFit::KeepLuminance);
    ASSERT_TRUE(expected);
    const fs::path work = fs::temp_directory_path() / "rudra-native-ffv1-rgb16-test";
    fs::create_directories(work);
    SequenceEncodeOptions options;
    options.target = "ffv1rgb16";
    options.peak_nits = 10000;
    options.shoulder = false;
    int n = 0;
    auto out = encode_sequence([&]() -> std::optional<NitsFrame> {
        return n++ < 2 ? std::optional<NitsFrame>(frame) : std::nullopt;
    }, work / "ramp.mkv", options);
    ASSERT_TRUE(out) << out.error().message;
    auto probe = run_tool({"ffprobe", "-v", "error", "-select_streams", "v:0", "-show_streams", "-of", "json", out->string()});
    ASSERT_TRUE(probe);
    const auto stream = json::parse(*probe)["streams"][0];
    EXPECT_EQ(stream["pix_fmt"], "gbrp16le");
    EXPECT_EQ(stream["bits_per_raw_sample"], "16");
    EXPECT_EQ(stream["color_range"], "pc");
    EXPECT_EQ(stream["color_space"], "gbr");
    EXPECT_EQ(stream["color_transfer"], "smpte2084");
    EXPECT_EQ(stream["color_primaries"], "bt2020");
    auto decoded = run_tool({"ffmpeg", "-v", "error", "-y", "-i", out->string(), "-f", "rawvideo", "-pix_fmt", "rgb48le", (work / "decoded.raw").string()});
    ASSERT_TRUE(decoded);
    std::ifstream input(work / "decoded.raw", std::ios::binary);
    std::vector<std::uint16_t> actual(expected->size() * 2);
    input.read(reinterpret_cast<char*>(actual.data()), actual.size() * sizeof(std::uint16_t));
    ASSERT_EQ(input.gcount(), actual.size() * sizeof(std::uint16_t));
    for (std::size_t i = 0; i < actual.size(); ++i) ASSERT_EQ(actual[i], (*expected)[i % expected->size()]) << i;
    input.close();
    fs::remove_all(work);
}

TEST(SequenceEncode, OptInQp4KeepsTransferAndMetadataWithoutCrf) {
    for (const auto* name : {"hdr10", "hlg"}) {
        const auto* target = find_sequence_target(name);
        ASSERT_NE(target, nullptr);
        const auto cmd = sequence_encode_command(*target, 128, 72, 24., 1000., 900, 300, .005,
                                                 "example.mp4", true, false, true);
        EXPECT_EQ(std::count(cmd.begin(), cmd.end(), "-crf"), 0);
        const auto it = std::find(cmd.begin(), cmd.end(), "-x265-params");
        ASSERT_NE(it, cmd.end());
        ASSERT_NE(it+1, cmd.end());
        const auto& params = *(it+1);
        EXPECT_TRUE(params.ends_with(":qp=4:psy-rd=0:psy-rdoq=0"));
        EXPECT_EQ(params.find("max-cll=900,300") != std::string::npos, target->name == "hdr10");
        EXPECT_NE(params.find(target->name == "hdr10" ? "transfer=smpte2084" : "transfer=arib-std-b67"),
                  std::string::npos);
    }
}

TEST(SequenceEncode, CommandsMatchReferenceWithPreciseLimitedRangeConversion) {
    const json idx = index();
    for (const auto& r : idx["runs"]) {
        SCOPED_TRACE(r["target"].get<std::string>());
        const SequenceTarget* t = find_sequence_target(r["target"].get<std::string>());
        const auto& rep = r["report"];
        const auto cmd = sequence_encode_command(*t, 128, 72, r["fps"].get<double>(), rep["peak_nits"].get<double>(),
                                                 rep["maxcll"].get<int>(), rep["maxfall"].get<int>(), 0.005,
                                                 "OUTPUT" + t->suffix, r["write_colr"].get<bool>(),
                                                 r["prores_metadata"].get<bool>());
        auto expected = r["command"].get<std::vector<std::string>>();
        // The recorded command predates FFmpeg 8's requirement to label the filtered YUV frames.
        auto vf = std::find(expected.begin(), expected.end(), "-vf");
        ASSERT_NE(vf, expected.end());
        ASSERT_NE(++vf, expected.end());
        if (vf->starts_with("scale="))
            *vf = "format=gbrp16le,zscale=matrixin=gbr:matrix=2020_ncl:rangein=full:range=limited:dither=none,format=" +
                   t->pix_fmt + ",setparams=range=tv:color_primaries=bt2020:color_trc=" +
                   (t->name == "hlg" ? "arib-std-b67" : "smpte2084") + ":colorspace=bt2020nc";
        EXPECT_EQ(cmd, expected);
    }
    EXPECT_EQ(expected_tags("av1").error().message, "unknown target 'av1'");
    EXPECT_EQ(tag_of(*expected_tags("hlg"), "color_transfer"), "arib-std-b67");
}

TEST(SequenceEncode, MeasuredLightIsTheReports) {
    // `deliver` measures MaxCLL and MaxFALL after Rec.709 -> Rec.2020 and the
    // shoulder, as the encoder writes it.
    std::vector<FrameStats> stats;
    auto paths = list_linear_frames(kDir / "frames");
    ASSERT_TRUE(paths);
    ASSERT_EQ(paths->size(), 3u);
    for (std::size_t i = 0; i < paths->size(); ++i) {
        auto f = load_linear_frame((*paths)[i], 203.0);
        ASSERT_TRUE(f);
        auto m = deliver_master_frame(std::move(*f), Primaries::Rec709, 1000.0);
        ASSERT_TRUE(m);
        stats.push_back(analyze_frame(*m, int(i)));
    }
    const auto sm = maxcll_maxfall(stats);
    const json idx = index();
    const auto& rep = idx["runs"][0]["report"];
    EXPECT_EQ(sm.maxcll, rep["maxcll"].get<int>());
    EXPECT_EQ(sm.maxfall, rep["maxfall"].get<int>());
    EXPECT_FALSE(list_linear_frames(kDir / "no-such").ok());
}

TEST(SequenceEncode, LiveEncodesCarryTheirTags) {
    if (!find_executable("ffmpeg") || !find_executable("ffprobe")) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    const fs::path work = fs::temp_directory_path() / "rudra-sequence-encode-test";
    fs::remove_all(work);
    const json idx = index();
    for (const auto& r : idx["runs"]) {
        SCOPED_TRACE(r["target"].get<std::string>());
        auto paths = list_linear_frames(kDir / "frames");
        ASSERT_TRUE(paths);
        std::size_t k = 0;
        SequenceEncodeOptions o;
        o.target = r["target"].get<std::string>();
        o.fps = r["fps"].get<double>();
        o.source = Primaries::Rec709;
        o.maxcll = r["report"]["maxcll"].get<int>();
        o.maxfall = r["report"]["maxfall"].get<int>();
        o.shoulder = false;
        std::string notes;
        o.note = [&](const std::string& n) { notes += n; };
        auto out = encode_sequence(
            [&]() -> std::optional<NitsFrame> {
                if (k >= paths->size()) return std::nullopt;
                auto f = load_linear_frame((*paths)[k++], 203.0);
                return *shoulder_to_peak(*f, 1000.0);
            },
            work / "shot", o);
        ASSERT_TRUE(out) << out.error().message;
        EXPECT_EQ(out->extension(), find_sequence_target(o.target)->suffix);
        auto tags = colour_tags(*out);
        ASSERT_TRUE(tags);
        const auto frame_tags = prores_frame_tags(*out);
        EXPECT_EQ(frame_tags.has_value(), !r["report"]["prores_frame_tags"].is_null());
        if (frame_tags) {
            for (const auto& [key, value] : *frame_tags)
                EXPECT_EQ(value, r["report"]["prores_frame_tags"][key].get<std::string>()) << key;
        }
        const auto colr = container_colr(*out);
        ASSERT_EQ(colr.has_value(), !r["container_colr"].is_null());
        // The colr atom is the container's second statement of the colour, and
        // what goes into it is the ffmpeg build's: the golden's build left
        // primaries and transfer unspecified there (HEVC too, whose VUI carries
        // them), 6.1 fills them in. Each field is the golden's or the stream's own.
        if (colr) {
            const auto stream = expected_tags(o.target);
            ASSERT_TRUE(stream);
            for (const auto& [key, value] : *colr) {
                const std::string golden = r["container_colr"][key].get<std::string>();
                if (key == "subtype" || value == golden) EXPECT_EQ(value, golden) << key;
                else EXPECT_EQ(value, tag_of(*stream, key)) << key << " (golden: " << golden << ")";
            }
        }
        // ProRes on a build whose colr atom carries BT.2020 and PQ: complete
        // tags and nothing to note (see above).
        if (is_prores(o.target) && complete_prores_tags(*tags)) {
            EXPECT_TRUE(notes.empty()) << notes;
            continue;
        }
        for (const auto& [key, value] : *tags) EXPECT_EQ(value, r["report"]["colour_tags"][key].get<std::string>());
        // The oracle's note, when this ffmpeg writes an incomplete colr atom for
        // a MOV (bt2020 primaries and PQ do not fit its legacy nclc), is the
        // native encode's note too. Old goldens have no "note" field: then none.
        const std::string want_note = r.value("note", std::string());
        if (want_note.empty()) EXPECT_TRUE(notes.empty()) << notes;
        else EXPECT_EQ(notes.substr(0, 5), "note:") << notes;
    }
    // Refusals, in the Python's order and words.
    SequenceEncodeOptions o;
    EXPECT_EQ(encode_sequence([] { return std::optional<NitsFrame>(); }, work / "x", o).error().message, "no frames to encode");
    o.target = "av1";
    EXPECT_EQ(encode_sequence([] { return std::optional<NitsFrame>(NitsFrame(72, 128)); }, work / "x", o).error().message,
              "unknown target 'av1'. Choose from: hdr10, hlg, prores422hq, prores4444, ffv1rgb16");
    o.target = "prores422hq";
    int n = 0;
    auto r = encode_sequence(
        [&]() -> std::optional<NitsFrame> { return n++ == 0 ? NitsFrame(72, 128) : NitsFrame(64, 128); }, work / "y", o);
    ASSERT_FALSE(r);
    EXPECT_EQ(r.error().message, "frame 1 is 128x64, the first was 128x72. A sequence must not change size.");
    fs::remove_all(work);
}

TEST(SequenceEncode, DeliverReportIsThePythons) {
    if (!find_executable("ffmpeg") || !find_executable("ffprobe")) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
#ifdef RUDRA_CLI_PATH
    const fs::path work = fs::temp_directory_path() / "rudra-deliver-cli-test";
    fs::remove_all(work);
    fs::create_directories(work);
    const json idx = index();
    for (const auto& r : idx["runs"]) {
        SCOPED_TRACE(r["target"].get<std::string>());
        auto p = run_process({RUDRA_CLI_PATH, "deliver", (kDir / "frames").string(), "--output", (work / "shot").string(),
                              "--target", r["target"].get<std::string>(), "--fps", "23.976", "--source-space", "rec709",
                              "--peak-fit", "scale"});   // the Python's fit: its report, byte for byte
        ASSERT_TRUE(p);
        ASSERT_EQ(p->exit_code, 0) << p->err;
        std::string got = p->out;
        // Windows writes the console in text mode: \r\n for the oracle's \n.
        for (std::size_t at = got.find("\r\n"); at != std::string::npos; at = got.find("\r\n", at)) got.erase(at, 1);
        const std::string file = (work / ("shot" + find_sequence_target(r["target"].get<std::string>())->suffix)).string();
        std::string escaped;
        for (char c : file) escaped += c == '\\' ? std::string("\\\\") : std::string(1, c);
        got.replace(got.find(escaped), escaped.size(), "OUTPUT" + find_sequence_target(r["target"].get<std::string>())->suffix);
        const std::string want = r["report_json"].get<std::string>() + "\n";
        // ProRes: the golden's build or one whose colr atom is complete (see above).
        if (is_prores(r["target"].get<std::string>()) && got != want)
            EXPECT_EQ(got, with_complete_colour_tags(want));
        else
            EXPECT_EQ(got, want);
    }
    fs::remove_all(work);
#else
    GTEST_SKIP() << "rudra-native is not built";
#endif
}

// The app's folder-to-movie export and `deliver` share deliver_linear_frames
// (16 Oct 2026): it reports a measuring pass then an encoding pass, and a stop
// leaves no movie behind.
TEST(SequenceEncode, LinearDeliveryReportsAndStops) {
    if (!find_executable("ffmpeg") || !find_executable("ffprobe")) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    const fs::path work = fs::temp_directory_path() / "rudra-linear-delivery-test";
    fs::remove_all(work);
    auto paths = list_linear_frames(kDir / "frames");
    ASSERT_TRUE(paths);
    SequenceEncodeOptions o;
    o.target = "hdr10";
    o.source = Primaries::Rec709;
    std::vector<LinearDeliveryProgress> seen;
    auto d = deliver_linear_frames(*paths, work / "shot", o, 203.0, [&](const LinearDeliveryProgress& p) { seen.push_back(p); });
    ASSERT_TRUE(d) << d.error().message;
    EXPECT_EQ(d->frames, int(paths->size()));
    EXPECT_TRUE(fs::exists(d->file));
    EXPECT_EQ(d->file.extension(), ".mp4");
    EXPECT_GT(d->metadata.maxcll, 0);
    ASSERT_FALSE(seen.empty());
    EXPECT_FALSE(seen.front().encoding);
    EXPECT_TRUE(seen.back().encoding);
    EXPECT_EQ(seen.back().done, paths->size());

    std::atomic<bool> stop{false};
    auto s = deliver_linear_frames(*paths, work / "stopped", o, 203.0,
                                   [&](const LinearDeliveryProgress& p) { if (p.encoding) stop = true; }, &stop);
    if (paths->size() > 1) {
        ASSERT_FALSE(s);
        EXPECT_EQ(s.error().code, ErrorCode::Cancelled);
        EXPECT_FALSE(fs::exists(work / "stopped.mp4"));
    }
    EXPECT_FALSE(deliver_linear_frames({}, work / "none", o, 203.0));
    fs::remove_all(work);
}

// Native only (27 Oct 2026): the 16-bit uncompressed RGB MOV ('b48r'), PQ,
// lossless, for a folder of frames as for the export queue.
TEST(SequenceEncode, SixteenBitRgbMovIsUncompressedPq) {
    if (!find_executable("ffmpeg") || !find_executable("ffprobe")) GTEST_SKIP() << "ffmpeg is not on PATH";
    const auto* t = find_sequence_target("rgb16mov");
    ASSERT_NE(t, nullptr);
    EXPECT_EQ(t->suffix, ".mov");
    const fs::path work = fs::temp_directory_path() / "rudra_seq_rgb16mov";
    fs::remove_all(work);
    fs::create_directories(work);
    SequenceEncodeOptions o;
    o.target = "rgb16mov";
    int n = 0;
    auto out = encode_sequence(
        [&]() -> std::optional<NitsFrame> {
            if (n++ == 3) return std::nullopt;
            NitsFrame f(36, 64);
            for (int c = 0; c < 3; ++c)
                for (std::size_t i = 0; i < f.plane_size(); ++i) f.plane(c)[i] = 0.5 + double(i % 997) * (c + 1);
            return f;
        },
        work / "shot", o);
    ASSERT_TRUE(out) << out.error().message;
    EXPECT_EQ(out->extension(), ".mov");
    auto tags = colour_tags(*out);
    ASSERT_TRUE(tags);
    EXPECT_EQ(tag_of(*tags, "color_space"), "gbr");
    EXPECT_EQ(tag_of(*tags, "color_transfer"), "smpte2084");
    EXPECT_EQ(tag_of(*tags, "color_primaries"), "bt2020");
    const auto cmd = sequence_encode_command(*t, 64, 36, 24.0, 1000.0, std::nullopt, std::nullopt, 0.005, *out, true, false);
    std::string all;
    for (const auto& a : cmd) all += a + " ";
    EXPECT_NE(all.find("-c:v rawvideo -pix_fmt rgb48be"), std::string::npos) << all;
}

// Finding F1 (5 Nov 2026): a clipped blue sky decodes to ~1200 nits of blue at
// ~150 nits of luminance. At a 1000-nit peak the Python's fit scales the whole
// pixel down for that one channel and the sky goes darker than the master;
// the delivery's default now keeps its luminance and gives up saturation.
namespace {
double y2020(double r, double g, double b) { return 0.2627 * r + 0.6780 * g + 0.0593 * b; }
NitsFrame sky_pixels() {
    NitsFrame f(1, 4);
    const double px[4][3] = {{100, 140, 1200}, {60, 90, 1150}, {300, 250, 200}, {900, 950, 1400}};
    for (int i = 0; i < 4; ++i)
        for (int c = 0; c < 3; ++c) f.plane(c)[std::size_t(i)] = px[i][c];
    return f;
}
}  // namespace

TEST(PeakFit, TheDeliveryKeepsASaturatedPixelsLuminance) {
    EXPECT_EQ(SequenceEncodeOptions{}.peak_fit, PeakFit::KeepLuminance);
    EXPECT_EQ(peak_fit_from_name("luminance"), PeakFit::KeepLuminance);
    EXPECT_EQ(peak_fit_from_name("scale"), PeakFit::Scale);
    EXPECT_FALSE(peak_fit_from_name("clip"));
    const NitsFrame in = sky_pixels();
    auto keep = shoulder_to_peak(in, 1000.0, PeakFit::KeepLuminance);
    auto scale = shoulder_to_peak(in, 1000.0, PeakFit::Scale);
    ASSERT_TRUE(keep && scale);
    for (std::size_t i = 0; i < 2; ++i) {   // the sky: luminance under the knee, blue over the peak
        const double y_in = y2020(in.plane(0)[i], in.plane(1)[i], in.plane(2)[i]);
        const double y_keep = y2020(keep->plane(0)[i], keep->plane(1)[i], keep->plane(2)[i]);
        const double y_scale = y2020(scale->plane(0)[i], scale->plane(1)[i], scale->plane(2)[i]);
        EXPECT_NEAR(std::log2(y_keep / y_in), 0.0, 1e-4) << i;
        EXPECT_LT(std::log2(y_scale / y_in), -0.1) << i;   // what F1 measured
        EXPECT_NEAR(std::max({keep->plane(0)[i], keep->plane(1)[i], keep->plane(2)[i]}), 1000.0, 0.1) << i;
        // Same hue direction: the chroma (pixel minus its luminance) only shrinks.
        const double k = (keep->plane(2)[i] - y_keep) / (in.plane(2)[i] - y_in);
        EXPECT_GT(k, 0.0);
        EXPECT_LT(k, 1.0);
        for (int c = 0; c < 2; ++c)
            EXPECT_NEAR(keep->plane(c)[i] - y_keep, k * (in.plane(c)[i] - y_in), 0.05) << i << " " << c;
    }
    for (int c = 0; c < 3; ++c) EXPECT_EQ(keep->plane(c)[2], scale->plane(c)[2]);   // inside the peak: untouched
    // Luminance past the knee: the shoulder rolls it off in both, and nothing goes over the peak.
    for (int c = 0; c < 3; ++c) EXPECT_LE(keep->plane(c)[3], 1000.0);
}

TEST(PeakFit, SaturatedRampStaysAtWhiteWhenTheShoulderRoundsToPeak) {
    NitsFrame in(1, 3);
    for (int c = 0; c < 3; ++c)
        for (int i = 0; i < 3; ++i)
            in.plane(c)[i] = c == 1 ? 6000.0 + 2000.0 * i : 0.0;
    auto keep = shoulder_to_peak(in, 1000, PeakFit::KeepLuminance);
    auto scale = shoulder_to_peak(in, 1000, PeakFit::Scale);
    ASSERT_TRUE(keep && scale);
    for (int c = 0; c < 3; ++c) {
        EXPECT_NEAR(keep->plane(c)[0], 1000.0, 0.01);
        EXPECT_NEAR(keep->plane(c)[1], 1000.0, 0.01);
        EXPECT_NEAR(keep->plane(c)[2], 1000.0, 0.01);
        EXPECT_NEAR(scale->plane(c)[2], c == 1 ? 1000.0 : 0.0, 0.01);
    }
    double scene[3] = {0.8, 1.1, 0.9};
    fit_to_peak(scene, 1.0, 1.0, PeakFit::KeepLuminance);
    for (double channel : scene) EXPECT_EQ(channel, 1.0);
}

TEST(PeakFit, NeutralPqCodesIncreaseThroughTheShoulder) {
    NitsFrame in(1, 10001);
    for (int c = 0; c < 3; ++c)
        for (int i = 0; i <= 10000; ++i) in.plane(c)[i] = i;
    const auto* target = find_sequence_target("ffv1rgb16");
    ASSERT_NE(target, nullptr);
    for (double peak : {1000.0, 2000.0, 4000.0}) {
        auto codes = encode_sequence_frame(in, *target, peak, Primaries::Rec2020, true, PeakFit::KeepLuminance);
        ASSERT_TRUE(codes);
        for (std::size_t i = 3; i < codes->size(); i += 3)
            ASSERT_GE((*codes)[i], (*codes)[i - 3]) << peak << " nits, input " << i / 3;
    }
}

TEST(PeakFit, HlgKeepsTheSceneLuminanceOfASaturatedPixel) {
    const SequenceTarget* t = find_sequence_target("hlg");
    ASSERT_NE(t, nullptr);
    const NitsFrame in = sky_pixels();
    auto fitted = shoulder_to_peak(in, 1000.0, PeakFit::KeepLuminance);
    ASSERT_TRUE(fitted);
    auto decode = [&](PeakFit fit) {
        auto codes = encode_sequence_frame(*fitted, *t, 1000.0, Primaries::Rec2020, false, fit);
        EXPECT_TRUE(codes);
        std::vector<double> y;
        const double a = 0.17883277, b = 1 - 4 * a, cc = 0.5 - a * std::log(4 * a), gamma = 1.2;
        for (std::size_t i = 0; i < 4; ++i) {
            double e[3];
            for (int c = 0; c < 3; ++c) {
                const double v = (*codes)[i * 3 + std::size_t(c)] / 65535.0;
                e[c] = v <= 0.5 ? v * v / 3.0 : (std::exp((v - cc) / a) + b) / 12.0;
            }
            const double ys = y2020(e[0], e[1], e[2]);
            y.push_back(1000.0 * std::pow(ys, gamma));   // the display's luminance (BT.2100 OOTF)
        }
        return y;
    };
    const auto keep = decode(PeakFit::KeepLuminance), scale = decode(PeakFit::Scale);
    for (std::size_t i = 0; i < 2; ++i) {
        const double y_ref = y2020(fitted->plane(0)[i], fitted->plane(1)[i], fitted->plane(2)[i]);
        EXPECT_NEAR(std::log2(keep[i] / y_ref), 0.0, 0.01) << i;   // 16-bit codes
        EXPECT_LT(std::log2(scale[i] / y_ref), -0.3) << i;          // the 0.70 stop of F1, give or take the pixel
    }
    EXPECT_NEAR(keep[2], scale[2], 1e-9);   // a pixel inside the range: the same codes
}
