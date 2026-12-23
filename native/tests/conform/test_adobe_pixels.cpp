#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "adobe_pixels.hpp"

// RUDRA.aex (1.5, 20 Dec 2026): the After Effects / Premiere Pro layouts and parameters, which need no Adobe SDK.

using namespace rudra_adobe;

namespace {
// A width x height RGBA gradient in 0..1 with alpha 1.
std::vector<float> gradient(int w, int h) {
    std::vector<float> v(std::size_t(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float* p = &v[(std::size_t(y) * w + x) * 4];
            p[0] = float(x) / (w - 1), p[1] = float(y) / (h - 1), p[2] = 0.25f, p[3] = 1.0f;
        }
    return v;
}
}  // namespace

TEST(AdobePixels, EveryLayoutRoundTripsWithPadding) {
    const int w = 7, h = 5;
    const auto rgba = gradient(w, h);
    for (Layout l : {Layout::argb8, Layout::argb16, Layout::argb32f, Layout::bgra8, Layout::bgra32f}) {
        const std::ptrdiff_t row = std::ptrdiff_t(w) * std::ptrdiff_t(bytes_per_pixel(l)) + 12;   // padded rows
        std::vector<unsigned char> buf(std::size_t(row) * h, 0xAB);
        Image img{l, buf.data(), row, w, h};
        from_rgba(rgba.data(), img);
        const auto back = to_rgba(img);
        const float tol = l == Layout::argb8 || l == Layout::bgra8 ? 0.5f / 255 : (l == Layout::argb16 ? 0.5f / 32768 : 0.0f);
        for (std::size_t i = 0; i < rgba.size(); ++i) ASSERT_NEAR(back[i], rgba[i], tol + 1e-7f) << int(l) << " " << i;
        EXPECT_EQ(buf[std::size_t(w) * bytes_per_pixel(l)], 0xAB) << "padding untouched, layout " << int(l);
    }
}

TEST(AdobePixels, ChannelOrderIsTheHostsOwn) {
    const float px[4] = {0.1f, 0.2f, 0.3f, 0.9f};   // R G B A
    float argb[4], bgra[4];
    from_rgba(px, Image{Layout::argb32f, argb, 16, 1, 1});
    from_rgba(px, Image{Layout::bgra32f, bgra, 16, 1, 1});
    EXPECT_FLOAT_EQ(argb[0], 0.9f); EXPECT_FLOAT_EQ(argb[1], 0.1f); EXPECT_FLOAT_EQ(argb[3], 0.3f);
    EXPECT_FLOAT_EQ(bgra[0], 0.3f); EXPECT_FLOAT_EQ(bgra[2], 0.1f); EXPECT_FLOAT_EQ(bgra[3], 0.9f);
    std::uint16_t a16[4];
    from_rgba(px, Image{Layout::argb16, a16, 8, 1, 1});
    EXPECT_EQ(a16[0], 29491);   // 0.9 * 32768, PF_MAX_CHAN16
}

TEST(AdobePixels, ParametersMapToTheOfxSettings) {
    Params p;
    p.source = 0; p.recovery = 3; p.output = 3; p.route = 9; p.limit = 5; p.exposure_ev = 7;
    const auto s = settings(p, "After Effects");
    EXPECT_EQ(s.source_curve, rudra_ofx::source_ids().at(std::size_t(rudra_ofx::default_source())));
    EXPECT_EQ(s.recovery_mode, "shadows");
    EXPECT_EQ(s.output, "pq_rec2020");
    EXPECT_EQ(s.route, "learned");   // clamped to the last choice
    EXPECT_EQ(s.limit, "band");
    EXPECT_DOUBLE_EQ(s.exposure_ev, 3.0);
    EXPECT_EQ(s.host_label, "After Effects");
    int n = 1;
    for (char c : source_menu()) n += c == '|';
    EXPECT_EQ(n, int(rudra_ofx::source_ids().size()));
}

TEST(AdobePixels, RendersTheSamePictureAsTheOfxPlugIn) {
    const int w = 32, h = 16;
    const auto rgba = gradient(w, h);
    std::vector<float> argb(rgba.size()), out(rgba.size());
    Image in{Layout::argb32f, argb.data(), w * 16, w, h}, dst{Layout::argb32f, out.data(), w * 16, w, h};
    from_rgba(rgba.data(), in);
    Params p;
    const auto o = render(p, "After Effects", in, dst);
    ASSERT_TRUE(o.error.empty()) << o.error;
    std::vector<float> want(rgba.size());
    rudra_ofx::Settings s = settings(p, "After Effects");
    s.flat_top = rudra_ofx::flat_top_below_white(rgba.data(), w * 4, w, h);
    ASSERT_TRUE(rudra_ofx::render(s, rgba.data(), w * 4, want.data(), w * 4, w, h).error.empty());
    const auto got = to_rgba(dst);
    for (std::size_t i = 0; i < got.size(); ++i) ASSERT_FLOAT_EQ(got[i], want[i]) << i;
}

TEST(AdobePixels, LinearOutputIn8BitsIsRefusedNotClipped) {
    const int w = 4, h = 4;
    std::vector<unsigned char> a(w * h * 4, 128), b(w * h * 4, 0);
    Params p;   // linear Rec.2020
    const auto o = render(p, "Premiere Pro", Image{Layout::bgra8, a.data(), w * 4, w, h}, Image{Layout::bgra8, b.data(), w * 4, w, h});
    EXPECT_NE(o.error.find("32-bit"), std::string::npos);
    p.output = 3;   // PQ fits in 8 bits
    EXPECT_TRUE(render(p, "Premiere Pro", Image{Layout::bgra8, a.data(), w * 4, w, h}, Image{Layout::bgra8, b.data(), w * 4, w, h}).error.empty());
}
