#include <gtest/gtest.h>
#include <algorithm>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <nlohmann/json.hpp>
#include "rudra/core/shadow_patch.hpp"

namespace rudra {
TEST(ShadowPatch, ExactOfflinePQ16AndCutBoundaries) {
    std::ifstream in(std::filesystem::path(RUDRA_GOLDEN_DIR) / "shadow_patch.json");
    ASSERT_TRUE(in);
    const auto data = nlohmann::json::parse(in);
    const auto rgb = data.at("rgb").get<std::vector<ShadowPixel>>();
    const auto y = data.at("y").get<std::vector<std::uint8_t>>();
    const auto pq = data.at("pq").get<std::vector<ShadowPixel>>();
    const auto expected = data.at("expected").get<std::vector<ShadowPixel>>();
    auto cuts = data.at("cuts").get<std::vector<std::size_t>>();
    const int w = data.at("width"), h = data.at("height");
    const std::size_t n = data.at("frames"), size = std::size_t(w)*h;
    ASSERT_EQ(rgb.size(),n*size);
    ASSERT_EQ(y.size(),n*size);
    ASSERT_EQ(pq.size(),n*size);
    ASSERT_EQ(expected.size(),n*size);
    std::vector<ShadowFrameView> frames;
    for (std::size_t i = 0; i < n; ++i)
        frames.push_back({std::span(rgb).subspan(i*size,size), std::span(y).subspan(i*size,size),
                          std::span(pq).subspan(i*size,size)});
    cuts.push_back(n);
    ShadowPatchFilter filter;
    for (std::size_t s = 1; s < cuts.size(); ++s) {
        for (auto i = cuts[s-1]; i < cuts[s]; ++i) {
            const auto begin = i - std::min<std::size_t>(2,i-cuts[s-1]);
            const auto end = std::min(i+3,cuts[s]);
            const auto output = filter.apply(std::span(frames).subspan(begin,end-begin),i-begin,w,h);
            ASSERT_EQ(output.size(), size);
            for (std::size_t k = 0; k < size; ++k)
                ASSERT_EQ(output[k],expected[i*size+k]) << "frame " << i << " pixel " << k;
        }
    }
}

TEST(ShadowPatch, RejectsIncompleteFramesAndMissingHistory) {
    ShadowPatchFilter filter;
    EXPECT_THROW(filter.apply({},0,1,1),std::invalid_argument);
    std::array<ShadowPixel,1> pixel{};
    std::array<std::uint8_t,1> y{16};
    ShadowFrameView view{pixel,y,pixel};
    std::array frames{view,view};
    EXPECT_THROW(filter.apply(frames,0,2,1),std::invalid_argument);
    EXPECT_THROW(filter.apply(frames,1,1,1),std::invalid_argument);
    EXPECT_THROW(filter.apply(frames,2,1,1),std::invalid_argument);
}

// The larger development comparison streams RGB16, Y8, master PQ16 and
// expected PQ16 from shadow_native.py. Keep the five-frame source window.
TEST(ShadowPatch, FullDevelopmentParity) {
    const auto* file = std::getenv("RUDRA_SHADOW_REFERENCE");
    if (!file) GTEST_SKIP() << "set RUDRA_SHADOW_REFERENCE for the full development replay";
    std::ifstream in(file,std::ios::binary);
    ASSERT_TRUE(in);
    constexpr int width = 1280, height = 720;
    constexpr std::size_t size = width*height;
    static_assert(sizeof(ShadowPixel) == 6);
    struct Frame {
        std::vector<ShadowPixel> rgb, pq, expected;
        std::vector<std::uint8_t> y;
    };
    std::deque<Frame> ring;
    ShadowPatchFilter filter;
    std::size_t current = 0, compared = 0;
    auto emit_frame = [&] {
        std::vector<ShadowFrameView> views;
        for (const auto& f : ring) views.push_back({f.rgb,f.y,f.pq});
        const auto actual = filter.apply(views,current,width,height);
        const auto& reference = ring[current].expected;
        const auto mismatch = std::mismatch(actual.begin(),actual.end(),reference.begin());
        if (mismatch.first != actual.end()) {
            ADD_FAILURE() << "frame " << compared << " pixel " << (mismatch.first - actual.begin())
                          << " output " << ::testing::PrintToString(*mismatch.first)
                          << " expected " << ::testing::PrintToString(*mismatch.second);
        }
        ++compared;
        if (++current > 2) {
            ring.pop_front();
            --current;
        }
    };
    auto flush = [&] {
        while (current < ring.size()) emit_frame();
        current = 0;
        ring.clear();
    };
    auto read = [&](auto& values) {
        values.resize(size);
        in.read(reinterpret_cast<char*>(values.data()),std::streamsize(size*sizeof(values[0])));
    };
    for (int i = 0; i < 48; ++i) {
        const int cut = in.get();
        ASSERT_TRUE(cut == 0 || cut == 1);
        if (cut) flush();
        auto& frame = ring.emplace_back();
        read(frame.rgb);
        read(frame.y);
        read(frame.pq);
        read(frame.expected);
        ASSERT_TRUE(in);
        if (ring.size() == current+3) emit_frame();
    }
    flush();
    EXPECT_EQ(compared, 48u);
    EXPECT_EQ(in.peek(), std::char_traits<char>::eof());
}
}  // namespace rudra
