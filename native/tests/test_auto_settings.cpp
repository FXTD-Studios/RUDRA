// 1.5 Step 7: the Auto button, first version (core/auto_settings.hpp).

#include <gtest/gtest.h>

#include <vector>

#include "rudra/core/auto_settings.hpp"

namespace rudra {
namespace {

std::vector<std::uint8_t> grey(int w, int h, std::uint8_t v = 120) { return std::vector<std::uint8_t>(std::size_t(w) * h * 3, v); }
void paint(std::vector<std::uint8_t>& img, int w, int x0, int y0, int x1, int y1, std::uint8_t v = 255) {
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            for (int c = 0; c < 3; ++c) img[(std::size_t(y) * w + x) * 3 + c] = v;
}

TEST(AutoSettings, ClipShapeFindsTheLargestAreaOfTheFillsMask) {
    constexpr int w = 200, h = 100;
    auto img = grey(w, h);
    EXPECT_DOUBLE_EQ(clip_shape(img.data(), w, h).full_pct, 0.0);
    paint(img, w, 10, 10, 50, 60);          // 2,000 px: 10 % of the frame
    paint(img, w, 100, 10, 104, 14);        // 16 px
    paint(img, w, 150, 50, 152, 51);        // 2 px: not an area
    img[(std::size_t(90) * w + 190) * 3] = 249;   // just under the fill's code: not in its mask
    img[(std::size_t(80) * w + 190) * 3 + 2] = 250;   // one channel at it: in (max(R, G, B)), alone
    EXPECT_NEAR(clip_shape(img.data(), w, h).full_pct, 100.0 * (2000 + 16 + 2 + 1) / (w * h), 1e-9);
    img[(std::size_t(80) * w + 190) * 3 + 2] = 120;
    const ClipShape s = clip_shape(img.data(), w, h);
    EXPECT_NEAR(s.largest_pct, 10.0, 1e-9);
    EXPECT_NEAR(s.full_pct, 100.0 * (2000 + 16 + 2) / (w * h), 1e-9);
    EXPECT_EQ(s.areas, 2);
    // Diagonal neighbours are separate areas (4-connected).
    auto d = grey(4, 4);
    paint(d, 4, 0, 0, 1, 1);
    paint(d, 4, 1, 1, 2, 2);
    EXPECT_NEAR(clip_shape(d.data(), 4, 4).largest_pct, 100.0 / 16, 1e-9);
}

TEST(AutoSettings, ChoosesCurveRouteFillAndOutputWithTheReason) {
    AutoInput in;
    in.movie = true;
    in.transfer = "bt709";
    in.clip_measured = true;
    in.clip = {0.4, 0.05, 6};   // small speculars
    in.learned_ready = true;
    in.ai_available = true;
    AutoChoice c = auto_choose(in);
    EXPECT_EQ(c.curve, kSuggestedVideoCurve);
    EXPECT_EQ(c.route, "analytic");   // not an ACES 2.0 grade
    EXPECT_FALSE(c.ai_fill);
    EXPECT_EQ(c.output, "sequence");
    EXPECT_EQ(c.image, "exr32");
    EXPECT_NE(c.reason.find("BT.1886 shoulder (tagged bt709; the shot's highlights are not read yet)"), std::string::npos)
        << c.reason;
    EXPECT_NE(c.reason.find("6 small area(s)"), std::string::npos) << c.reason;
    // One large clipped area: AI fill on.
    in.clip = {3.0, 2.5, 2};
    c = auto_choose(in);
    EXPECT_TRUE(c.ai_fill);
    EXPECT_NE(c.reason.find("AI fill on (one clipped area of 2.50 %"), std::string::npos) << c.reason;
    // ... unless AI generation is off: said, not done.
    in.ai_available = false;
    c = auto_choose(in);
    EXPECT_FALSE(c.ai_fill);
    EXPECT_NE(c.reason.find("AI generation is off"), std::string::npos) << c.reason;
    // ACES chosen by the colorist is kept, and the learned route taken when the model is loaded.
    in.current = SourceCurve::Aces;
    c = auto_choose(in);
    EXPECT_EQ(c.curve, SourceCurve::Aces);
    EXPECT_EQ(c.route, "aces");
    EXPECT_EQ(c.image, "exr16");
    // 1.5 final (7 Dec 2026): no AI fill on the learned route, said, even with AI generation on
    in.ai_available = true;
    c = auto_choose(in);
    EXPECT_FALSE(c.ai_fill);
    EXPECT_NE(c.reason.find("AI fill off (the learned ACES 2.0 route"), std::string::npos) << c.reason;
    in.ai_available = false;
    in.learned_ready = false;
    EXPECT_EQ(auto_choose(in).route, "analytic");
    // Nothing clipped; not measured; a still.
    in = {};
    in.clip_measured = true;
    c = auto_choose(in);
    EXPECT_EQ(c.output, "still");
    EXPECT_NE(c.reason.find("nothing is clipped"), std::string::npos) << c.reason;
    in.clip_measured = false;
    EXPECT_NE(auto_choose(in).reason.find("not measured"), std::string::npos);
    // An HDR source: nothing changed.
    in = {};
    in.movie = true;
    in.transfer = "smpte2084";
    in.current = SourceCurve::Bt1886;
    c = auto_choose(in);
    EXPECT_TRUE(c.hdr_source);
    EXPECT_EQ(c.curve, SourceCurve::Bt1886);
    EXPECT_NE(c.reason.find("tagged HDR"), std::string::npos) << c.reason;
}

TEST(AutoSettings, UsesTheStillTransferIndependentlyOfTheProfileDescription) {
    AutoInput in;
    in.still_tag = "cicp";
    in.still_profile = "cICP colour primaries 9";
    in.current = SourceCurve::Aces;
    in.cicp_transfer = 16;
    EXPECT_TRUE(auto_choose(in).hdr_source);
    EXPECT_EQ(auto_choose(in).curve, SourceCurve::Aces);

    in.current.reset();
    in.cicp_transfer = 13;
    EXPECT_FALSE(auto_choose(in).hdr_source);
    EXPECT_EQ(auto_choose(in).curve, SourceCurve::Clip);
}

TEST(AutoSettings, TheShotsHighlightsChooseBetweenTheShoulderAndReinhard) {
    // 1.5 row 72 (9 Dec 2026): where the tags can only say video, how the shot's highlights end chooses.
    AutoInput in;
    in.movie = true;
    in.transfer = "bt709";
    in.clip_measured = true;
    in.clip = {3.0, 2.5, 2};                              // one large clipped area
    in.ai_available = true;
    in.highlights = HighlightEnd{-0.68, -8.9, 0.0, 12};   // testwindow's: near white, soft, no flat 255
    AutoChoice c = auto_choose(in);
    EXPECT_EQ(c.curve, SourceCurve::Reinhard);
    EXPECT_TRUE(c.from_picture);
    EXPECT_NE(c.reason.find("Reinhard (tagged bt709; the highlights reach near white and roll off softly"), std::string::npos)
        << c.reason;
    EXPECT_EQ(c.reason.find("(few pixels"), std::string::npos) << c.reason;   // no bracket inside the bracket
    EXPECT_FALSE(c.ai_fill);   // AI fill was checked with the shoulder only: not paired with Reinhard, said
    EXPECT_NE(c.reason.find("AI fill is checked with the BT.1886 shoulder"), std::string::npos) << c.reason;
    EXPECT_EQ(c.route, "analytic");
    in.highlights = HighlightEnd{-1.28, -1.43, 0.087, 12};   // 04V's: they pile up at 255
    c = auto_choose(in);
    EXPECT_EQ(c.curve, SourceCurve::Bt1886Shoulder);
    EXPECT_FALSE(c.from_picture);
    EXPECT_TRUE(c.ai_fill);
    EXPECT_NE(c.reason.find("pile up at 255"), std::string::npos) << c.reason;
    // An sRGB still keeps its tag's curve; ACES set by the colorist is kept; not read yet: the shoulder, said.
    in = {};
    in.still_tag = "srgb";
    in.highlights = HighlightEnd{-0.68, -8.9, 0.0, 1};
    EXPECT_EQ(auto_choose(in).curve, SourceCurve::Clip);
    in = {};
    in.movie = true;
    in.current = SourceCurve::Aces;
    in.highlights = HighlightEnd{-0.68, -8.9, 0.0, 12};
    EXPECT_EQ(auto_choose(in).curve, SourceCurve::Aces);
    in = {};
    in.movie = true;
    c = auto_choose(in);
    EXPECT_EQ(c.curve, SourceCurve::Bt1886Shoulder);
    EXPECT_NE(c.reason.find("highlights are not read yet"), std::string::npos) << c.reason;
    // EXR frames are linear: the rule does not read them, and Auto does not wait for it.
    in.picture_rule = false;
    in.highlights = HighlightEnd{-0.68, -8.9, 0.0, 12};
    c = auto_choose(in);
    EXPECT_EQ(c.curve, SourceCurve::Bt1886Shoulder);
    EXPECT_EQ(c.reason.find("highlights"), std::string::npos) << c.reason;
}

}  // namespace
}  // namespace rudra
