// Sequence open against ui/sequence.py (goldens from tools/emit_sequence_golden.py):
// the same layouts rebuilt here must give the same frame names in the same
// order, and the same messages, as Sequence.open and describe().

#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <fstream>

#include <nlohmann/json.hpp>

#include "rudra/media/sequence.hpp"
#include "rudra/platform/hash.hpp"
#include "rudra/platform/process.hpp"
#include "rudra/media/exr_input.hpp"
#ifdef RUDRA_HAVE_STILL_DECODE
#include "rudra/media/still.hpp"
#endif

using namespace rudra;
namespace fs = std::filesystem;

namespace {

nlohmann::json golden() {
    std::ifstream in(fs::path(RUDRA_GOLDEN_DIR) / "sequence" / "index.json");
    return nlohmann::json::parse(in);
}

fs::path build(const nlohmann::json& g) {
    const fs::path root = fs::temp_directory_path() / "rudra_sequence_test";
    fs::remove_all(root);
    fs::create_directories(root);
    for (const auto& [folder, entries] : g["layouts"].items()) {
        fs::create_directories(root / folder);
        for (const auto& e : entries) {
            const std::string n = e.get<std::string>();
            if (n.back() == '/') fs::create_directories(root / folder / n.substr(0, n.size() - 1));
            else std::ofstream(root / folder / n, std::ios::binary);
        }
    }
    for (const auto& f : g["files"]) std::ofstream(root / f.get<std::string>(), std::ios::binary);
    return fs::canonical(root);
}

std::string replace_all(std::string s, const std::string& from, const std::string& to) {
    for (std::size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size()))
        s.replace(at, from.size(), to);
    return s;
}

// The Python ran on POSIX paths; on Windows compare with '/' throughout.
std::string portable(std::string s, const fs::path& root) {
    s = replace_all(s, root.string(), "<root>");
#if defined(_WIN32)
    for (char& c : s)
        if (c == '\\') c = '/';
#endif
    return s;
}

}  // namespace

TEST(Sequence, SuffixListsMatchPython) {
    const auto g = golden();
    EXPECT_EQ(g["frame_suffixes"].get<std::vector<std::string>>(), frame_suffixes());
    EXPECT_EQ(g["video_suffixes"].get<std::vector<std::string>>(), video_suffixes());
}

TEST(Sequence, OpensLikeThePython) {
    const auto g = golden();
    const fs::path root = build(g);
    for (const auto& c : g["cases"]) {
        SCOPED_TRACE(c["name"].get<std::string>());
        const std::string raw = replace_all(c["raw"].get<std::string>(), "<root>", root.string());
        const auto r = open_sequence(raw);
        if (c.contains("error") && c["error"].get<std::string>().rfind("ffprobe found no video frames", 0) == 0 &&
            (!find_executable("ffmpeg") || !find_executable("ffprobe"))) {
            ASSERT_FALSE(r.ok());   // without ffmpeg a video is refused before it is counted
            EXPECT_EQ(r.error().message.rfind("ffmpeg is not on PATH", 0), 0u) << r.error().message;
            continue;
        }
        if (c.contains("error")) {
            ASSERT_FALSE(r.ok());
            EXPECT_EQ(portable(r.error().message, root), c["error"].get<std::string>());
            continue;
        }
        ASSERT_TRUE(r.ok()) << r.error().message;
        const auto& seq = r.value();
        EXPECT_EQ(seq.kind, c["kind"].get<std::string>());
        EXPECT_EQ(seq.count(), c["count"].get<int>());
        EXPECT_EQ(seq.path.filename().string(), c["name_field"].get<std::string>());
        EXPECT_EQ(portable(seq.path.string(), root), c["path"].get<std::string>());
        std::vector<std::string> names;
        for (int i = 0; i < seq.count(); ++i) names.push_back(seq.name_of(i));
        EXPECT_EQ(names, c["names"].get<std::vector<std::string>>());
    }
    fs::remove_all(root);
}

TEST(Sequence, NaturalOrder) {
    EXPECT_TRUE(natural_less("frame_2.png", "frame_10.png"));
    EXPECT_FALSE(natural_less("frame_10.png", "frame_2.png"));
    EXPECT_TRUE(natural_less("Frame_3.PNG", "frame_007.png"));
    EXPECT_TRUE(natural_less("a10b2", "a10b10"));
    EXPECT_FALSE(natural_less("x07", "x7"));   // equal keys: the sort keeps directory order
    EXPECT_FALSE(natural_less("x7", "x07"));
}

// Phase 4 step 11: a movie opens as a shot, counted by its packets, each frame
// extracted by seeking into the Studio's cache as the Python extracts it.
TEST(Sequence, AVideoOpensAndReadsLikeThePython) {
    if (!find_executable("ffmpeg") || !find_executable("ffprobe")) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    std::ifstream in(fs::path(RUDRA_GOLDEN_DIR) / "sequence" / "video.json");
    const auto v = nlohmann::json::parse(in);
    auto version = run_process({"ffmpeg", "-version"});
    ASSERT_TRUE(version);
    // The frame files' bytes depend on more than the ffmpeg version line: swscale's YUV-to-RGB path differs by
    // CPU (its SIMD kernels are not bit-exact) and the PNG bytes by the zlib build. So the Python's hashes are
    // checked only on the machine that made them (RUDRA_GOLDEN_MACHINE=1, same ffmpeg); everywhere else each
    // frame must decode and come out the same twice (29 Oct 2026: the cloud's 6.1.1 failed on bytes alone).
    const bool same_build = version->out.substr(0, version->out.find_first_of("\r\n")) == v["ffmpeg"].get<std::string>() &&
                            std::getenv("RUDRA_GOLDEN_MACHINE") != nullptr;
    const fs::path root = fs::temp_directory_path() / "rudra_sequence_video_test";
    fs::remove_all(root);
    fs::create_directories(root);
    for (const auto& [name, clip] : v["clips"].items())
        fs::copy_file(fs::path(RUDRA_GOLDEN_DIR) / "video" / "clips" / clip.get<std::string>(), root / name);
    const fs::path croot = fs::canonical(root);
    ASSERT_EQ(v["cases"].size(), 2u);
    for (const auto& c : v["cases"]) {
        SCOPED_TRACE(c["name"].get<std::string>());
        auto r = open_sequence(replace_all(c["raw"].get<std::string>(), "<root>", croot.string()));
        ASSERT_TRUE(r) << r.error().message;
        EXPECT_EQ(r->kind, "video");
        EXPECT_EQ(r->count(), c["count"].get<int>());
        EXPECT_EQ(r->path.filename().string(), c["name_field"].get<std::string>());
        EXPECT_EQ(portable(r->path.string(), croot), c["path"].get<std::string>());
        ASSERT_TRUE(r->fps.has_value());
        EXPECT_EQ(*r->fps, c["fps"].get<double>());
        std::vector<std::string> names;
        for (int i = 0; i < r->count(); ++i) names.push_back(r->name_of(i));
        EXPECT_EQ(names, c["names"].get<std::vector<std::string>>());
        for (const auto& [idx, sha] : c["frame_sha256"].items()) {
            const int i = std::stoi(idx);
            fs::remove(r->frames[std::size_t(i)]);   // extracted here, not left from an earlier run
            auto f = sequence_frame_file(*r, i);
            ASSERT_TRUE(f) << f.error().message;
            EXPECT_TRUE(fs::is_regular_file(*f));
            if (same_build) {
                std::ifstream b(*f, std::ios::binary);
                const std::string bytes{std::istreambuf_iterator<char>(b), std::istreambuf_iterator<char>()};
                EXPECT_EQ(sha256_hex(std::as_bytes(std::span(bytes.data(), bytes.size()))), sha.get<std::string>());
            }
#ifdef RUDRA_HAVE_STILL_DECODE
            EXPECT_TRUE(decode_sdr_file(*f).ok());
#endif
            auto file_sha = [](const fs::path& p) {
                std::ifstream b(p, std::ios::binary);
                const std::string bytes{std::istreambuf_iterator<char>(b), std::istreambuf_iterator<char>()};
                return sha256_hex(std::as_bytes(std::span(bytes.data(), bytes.size())));
            };
            const std::string first = file_sha(*f);
            // A frame file named by the sequence is extracted on demand by anyone who holds its path.
            fs::remove(*f);
            auto again = ensure_frame_file(r->frames[std::size_t(i)]);
            ASSERT_TRUE(again);
            EXPECT_TRUE(fs::is_regular_file(*again));
            EXPECT_EQ(file_sha(*again), first);   // the same frame, the same bytes, on this machine
        }
        EXPECT_EQ(sequence_frame_file(*r, r->count()).error().message, c["outside_error"].get<std::string>());
    }
    fs::remove_all(root);
}

// 1.3.2 (27 Nov 2026, user feedback): File > Import image sequence takes one frame and finds its numbered siblings.
TEST(Sequence, ANumberedSequenceIsFoundFromOneOfItsFrames) {
    const fs::path d = fs::temp_directory_path() / "rudra_numbered_test";
    fs::remove_all(d);
    fs::create_directories(d);
    for (const char* n : {"SH010.0998.exr", "SH010.0999.EXR", "SH010.1000.exr", "SH010.1001.exr", "SH010.10002.exr", "SH010.1000.png",
                          "SH020.1000.exr", "SH010.v2.exr", "SH010.1000_matte.exr"})
        std::ofstream(d / n, std::ios::binary);
    const auto seq = numbered_sequence_of(d / "SH010.1000.exr");
    std::vector<std::string> names;
    for (const auto& p : seq) names.push_back(p.filename().string());
    EXPECT_EQ(names, (std::vector<std::string>{"SH010.0998.exr", "SH010.0999.EXR", "SH010.1000.exr", "SH010.1001.exr", "SH010.10002.exr"}));
    std::ofstream(d / "plate.exr", std::ios::binary);
    EXPECT_EQ(numbered_sequence_of(d / "plate.exr"), std::vector<fs::path>{d / "plate.exr"});   // no number: itself
    fs::remove_all(d);
}

// 29 Nov 2026 (user feedback: "like Nuke"): one frame opens its range; a gap holds the nearest frame.
TEST(Sequence, ANumberedSequenceHasItsRangeAndHoldsTheNearestFrameInAGap) {
    const fs::path d = fs::temp_directory_path() / "rudra_numbered_gaps_test";
    fs::remove_all(d);
    fs::create_directories(d);
    for (const char* n : {"SH010.1001.exr", "SH010.1002.exr", "SH010.1005.exr", "SH010.1006.exr", "SH010.1010.exr",
                          "SH020.0001.exr", "SH020.0002.exr", "plate.exr", "notes.txt"})
        std::ofstream(d / n, std::ios::binary);
    const NumberedSequence s = numbered_sequence(d / "SH010.1005.exr");
    EXPECT_TRUE(s.numbered());
    EXPECT_EQ(s.first, 1001);
    EXPECT_EQ(s.last, 1010);
    EXPECT_EQ(s.pattern, "SH010.####.exr");
    EXPECT_EQ(s.files.size(), 5u);
    EXPECT_EQ(s.missing, (std::vector<long long>{1003, 1004, 1007, 1008, 1009}));
    std::vector<std::string> held;
    for (const auto& p : s.frames) held.push_back(p.filename().string());
    // 1003 is nearer 1002, 1004 nearer 1005; 1008 is a tie between 1006 and 1010: the earlier one.
    EXPECT_EQ(held, (std::vector<std::string>{"SH010.1001.exr", "SH010.1002.exr", "SH010.1002.exr", "SH010.1005.exr",
                                              "SH010.1005.exr", "SH010.1006.exr", "SH010.1006.exr", "SH010.1006.exr",
                                              "SH010.1010.exr", "SH010.1010.exr"}));
    EXPECT_EQ(missing_frames_text(s.missing), "1003-1004, 1007-1009");
    EXPECT_EQ(missing_frames_text({1, 3, 5}, 2), "1, 3 and 1 more");

    const NumberedSequence still = numbered_sequence(d / "plate.exr");
    EXPECT_FALSE(still.numbered());
    EXPECT_EQ(still.frames, std::vector<fs::path>{d / "plate.exr"});
    EXPECT_EQ(still.pattern, "plate.exr");

    // The folder: two sequences and a still, in the order of their first files.
    const auto all = numbered_sequences_in(d);
    ASSERT_EQ(all.size(), 3u);
    EXPECT_EQ(all[0].pattern, "plate.exr");
    EXPECT_EQ(all[1].pattern, "SH010.####.exr");
    EXPECT_EQ(all[2].pattern, "SH020.####.exr");
    EXPECT_EQ(all[2].frames.size(), 2u);
    fs::remove_all(d);
}

TEST(Sequence, VariantsThatDifferInANumberAreNotASequence) {
    const fs::path d = fs::temp_directory_path() / "rudra_numbered_variants_test";
    fs::remove_all(d);
    fs::create_directories(d);
    for (const char* n : {"png8_rgb.png", "png16_rgb.png", "frame1.png", "frame2.png", "frame3.png", "frame5.png"})
        std::ofstream(d / n, std::ios::binary);
    EXPECT_FALSE(numbered_sequence(d / "png8_rgb.png").numbered());   // 8 and 16: variants, not frames 8 to 16
    // Asked for (File > Import image sequence), two numbered siblings are a sequence (1.3.3, PR review).
    for (const char* n : {"take1.png", "take2.png"}) std::ofstream(d / n, std::ios::binary);
    EXPECT_FALSE(numbered_sequence(d / "take1.png").numbered());
    EXPECT_EQ(numbered_sequence(d / "take1.png", true).frames.size(), 2u);
    EXPECT_EQ(numbered_sequence(d / "png16_rgb.png").frames, std::vector<fs::path>{d / "png16_rgb.png"});
    const NumberedSequence f = numbered_sequence(d / "frame2.png");   // unpadded, but 4 of 5 frames: a sequence
    EXPECT_TRUE(f.numbered());
    EXPECT_EQ(f.frames.size(), 5u);
    EXPECT_EQ(f.missing, std::vector<long long>{4});
    const auto all = numbered_sequences_in(d);
    ASSERT_EQ(all.size(), 5u);   // frame#.png, each variant by itself, and take1 and take2 (not asked for)
    EXPECT_TRUE(all[0].numbered());
    EXPECT_FALSE(all[1].numbered());
    EXPECT_FALSE(all[2].numbered());
    fs::remove_all(d);
}

// 1.3.3 (PR #110 review): a frame number past 10^9 is read whole, not capped into another file's number.
TEST(Sequence, LongFrameNumbersStayApart) {
    const fs::path d = fs::temp_directory_path() / "rudra_numbered_long_test";
    fs::remove_all(d);
    fs::create_directories(d);
    for (const char* n : {"shot.10000000000.exr", "shot.10000000001.exr"}) std::ofstream(d / n, std::ios::binary);
    const NumberedSequence s = numbered_sequence(d / "shot.10000000000.exr", true);
    EXPECT_EQ(s.files.size(), 2u);
    EXPECT_EQ(s.first, 10000000000LL);
    EXPECT_EQ(s.last, 10000000001LL);
    fs::remove_all(d);
}

TEST(Sequence, NumbersTooSparseToBeFramesAreNotFilled) {
    const fs::path d = fs::temp_directory_path() / "rudra_numbered_sparse_test";
    fs::remove_all(d);
    fs::create_directories(d);
    for (const char* n : {"scan_20251101.exr", "scan_20251129.exr", "scan_20260301.exr"}) std::ofstream(d / n, std::ios::binary);
    const NumberedSequence s = numbered_sequence(d / "scan_20251129.exr");
    EXPECT_EQ(s.frames.size(), 3u);   // the files, not ten thousand held frames
    EXPECT_TRUE(s.missing.empty());
    fs::remove_all(d);
}

// 29 Nov 2026: an EXR's colourspace to linear Rec.709, as a Read's colorspace.
TEST(ExrInput, AcesIsConvertedToRec709AndWhiteStaysWhite) {
    for (ExrInput e : all_exr_inputs()) EXPECT_EQ(exr_input_from_id(exr_input_id(e)), e);
    EXPECT_FALSE(exr_input_from_id("rec2020"));
    for (ExrInput e : {ExrInput::ACEScg, ExrInput::ACES2065_1}) {
        float r = 0.18f, g = 0.18f, b = 0.18f;   // grey stays grey
        exr_to_linear_rec709(e, r, g, b);
        EXPECT_NEAR(r, 0.18f, 1e-5f);
        EXPECT_NEAR(g, 0.18f, 1e-5f);
        EXPECT_NEAR(b, 0.18f, 1e-5f);
    }
    float r = 1.0f, g = 0.0f, b = 0.0f;   // AP1 red is outside Rec.709: more red, negative green and blue
    exr_to_linear_rec709(ExrInput::ACEScg, r, g, b);
    EXPECT_NEAR(r, 1.70505f, 1e-4f);
    EXPECT_NEAR(g, -0.13026f, 1e-4f);
    EXPECT_NEAR(b, -0.02400f, 1e-4f);
    float lr = 0.5f, lg = 0.25f, lb = 0.125f;
    exr_to_linear_rec709(ExrInput::LinearRec709, lr, lg, lb);
    EXPECT_FLOAT_EQ(lr, 0.5f);
    EXPECT_NEAR(exr_code(ExrInput::LinearRec709, 0.18f), std::pow(0.18f, 1.0f / 2.4f), 1e-6f);
    EXPECT_FLOAT_EQ(exr_code(ExrInput::SRGB, 0.5f), 0.5f);   // display codes already
    EXPECT_FLOAT_EQ(exr_code(ExrInput::LinearRec709, 4.0f), 1.0f);
    EXPECT_FLOAT_EQ(exr_code(ExrInput::ACEScg, -0.2f), 0.0f);
    const float ap1[8] = {0.713f, 0.293f, 0.165f, 0.830f, 0.128f, 0.044f, 0.32168f, 0.33767f};
    EXPECT_EQ(exr_input_from_chromaticities(ap1), ExrInput::ACEScg);
    const float p3[8] = {0.680f, 0.320f, 0.265f, 0.690f, 0.150f, 0.060f, 0.3127f, 0.3290f};
    EXPECT_FALSE(exr_input_from_chromaticities(p3));   // not one RUDRA converts: no suggestion
}

// 1.3.3: a name in another script (Arabic here) is found, and its pattern comes back as UTF-8. On Windows the names
// went through the ANSI code page before, which throws for a name it cannot spell: a drop of such a frame crashed.
TEST(Sequence, ANonAsciiSequenceIsFoundAndNamedInUtf8) {
    const fs::path d = fs::temp_directory_path() / "rudra_numbered_utf8_test";
    fs::remove_all(d);
    fs::create_directories(d);
    const std::string stem = "\xd9\x85\xd8\xb4\xd9\x87\xd8\xaf";   // "مشهد" (scene)
    for (const char* n : {".0001.exr", ".0002.exr", ".0004.exr"}) {
        const std::string name = stem + n;
        std::ofstream(d / fs::path(std::u8string(name.begin(), name.end())), std::ios::binary);
    }
    const std::string first = stem + ".0002.exr";
    const NumberedSequence s = numbered_sequence(d / fs::path(std::u8string(first.begin(), first.end())));
    EXPECT_TRUE(s.numbered());
    EXPECT_EQ(s.pattern, stem + ".####.exr");
    EXPECT_EQ(s.frames.size(), 4u);
    EXPECT_EQ(s.missing, std::vector<long long>{3});
    const std::u8string folder = d.u8string();
    auto opened = open_sequence(std::string(folder.begin(), folder.end()));
    ASSERT_TRUE(opened) << opened.error().message;
    EXPECT_EQ(opened->count(), 3);
    fs::remove_all(d);
}
