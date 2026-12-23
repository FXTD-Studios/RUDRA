// AI fill in After Effects and Premiere Pro (23 Dec 2026, adobe/adobe_fill.hpp): the hidden parameter, the hosts' frame
// numbers, and the buttons, from Generate through the frames collected and the job (the stand-in engine started as
// ofx_job.py) to the stored fill. No Adobe SDK: adobe/plugin.cpp only carries these to the hosts.
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "adobe_fill.hpp"
#include "fill_store.hpp"

using namespace rudra_adobe;
namespace fs = std::filesystem;
namespace fill = rudra::ofx_fill;

namespace {

constexpr int kW = 24, kH = 12;

void set_env(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

// A Rec.709 ramp with a clipped patch, ARGB float (After Effects at 32 bits); `shift` makes another picture.
std::vector<float> argb(float shift = 0.0f) {
    std::vector<float> p(std::size_t(kW) * kH * 4);
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            float* q = &p[(std::size_t(y) * kW + std::size_t(x)) * 4];
            const bool clipped = x > 16 && y < 5;
            q[0] = 1.0f;
            q[1] = clipped ? 1.0f : std::min(1.0f, 0.8f * float(x) / (kW - 1) + shift);
            q[2] = clipped ? 1.0f : std::min(1.0f, 0.8f * float(y) / (kH - 1) + shift);
            q[3] = clipped ? 1.0f : 0.3f;
        }
    return p;
}

struct FakeUi {
    std::vector<std::string> said, asked;
    std::string typed;          // what edit_prompt answers with; its first text when empty
    std::string offered, note;  // what it was opened with
    bool ok = true, sure = true;
    int shown = 0, closed = 0;
    std::function<Ui::Progress()> poll;
    std::function<std::string()> cancel;
    Ui ui() {
        Ui u;
        u.edit_prompt = [this](std::string& t, const std::string& n) {
            offered = t, note = n;
            if (!typed.empty()) t = typed;
            return ok;
        };
        u.message = [this](const std::string& m) { said.push_back(m); };
        u.confirm = [this](const std::string& m) {
            asked.push_back(m);
            return sure;
        };
        u.progress = [this](std::function<Ui::Progress()> p, std::function<std::string()> c) { ++shown, poll = std::move(p), cancel = std::move(c); };
        u.close_progress = [this] { ++closed; };
        return u;
    }
};

class AdobeFill : public ::testing::Test {
protected:
    void SetUp() override {
        for (int i = 0; i < 400 && fill::prompt_embed_running(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        root_ = fs::temp_directory_path() / "rudra_adobe_fill_test";
        std::error_code ec;
        fs::remove_all(root_, ec);
        fs::create_directories(root_ / "repo" / "rudra" / "genfill");
        std::ofstream(root_ / "repo" / "rudra" / "genfill" / "ofx_job.py") << "# stand-in\n";
        fs::create_directories(root_ / "base" / "transformer");
        std::ofstream(root_ / "base" / "transformer" / "config.json") << "{}";
        std::ofstream(root_ / "lora.safetensors") << "x";
        const nlohmann::json j = {{"genfill",
                                   {{"python", fs::path(RUDRA_OFX_FAKE_ENGINE).generic_string()},
                                    {"repo", (root_ / "repo").generic_string()},
                                    {"base", (root_ / "base").generic_string()},
                                    {"lora", (root_ / "lora.safetensors").generic_string()}}}};
        std::ofstream(root_ / "ofx_engine.json") << j.dump();
        set_env("RUDRA_OFX_FILL_ROOT", (root_ / "store").string());
        set_env("RUDRA_OFX_ENGINE_CONFIG", (root_ / "ofx_engine.json").string());
        set_env("RUDRA_OFX_FAKE_JOB", "");
        set_env("RUDRA_OFX_FAKE_SUGGEST", "");
        set_env("RUDRA_OFX_FILL_FREE_BYTES", "");
    }
    rudra_ofx::Outcome draw(int frame, const std::vector<float>& in, bool full = true) {
        std::vector<float> px = in;
        out_.assign(px.size(), 0.0f);
        const auto o = render_fill(p_, st_, host_, frame, full, Image{Layout::argb32f, px.data(), kW * 16, kW, kH},
                                   Image{Layout::argb32f, out_.data(), kW * 16, kW, kH});
        EXPECT_EQ(o.error, "");
        return o;
    }
    Pressed hit(Press what) {
        const Pressed r = press(what, p_, st_, host_, clip_, ui_.ui());
        if (r.turn_on) p_.ai_fill = true;
        return r;
    }
    std::string state(int frame = 0) const { return rudra_ofx::ai_progress(fill_settings(p_, st_, host_, frame, true)).state; }
    bool wait_for(const std::string& want) const {
        for (int i = 0; i < 200 && state() != want; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        return state() == want;
    }
    fs::path root_;
    Params p_;
    FillState st_;
    std::string host_ = "After Effects";
    Clip clip_{100, 102, 100};   // three frames the host numbers 100 to 102
    FakeUi ui_;
    std::vector<float> out_;
};

}  // namespace

TEST_F(AdobeFill, TheStateIsPackedInAFixedSizeAndAnythingElseIsTheDefault) {
    FillState s;
    s.shot_id = "0123456789abcdef", s.prompt = "sky \xC3\xA9 \xD8\xB3\xD9\x85\xD8\xA7\xD8\xA1", s.origin = -12, s.first = 3, s.count = 40, s.take = 2, s.shown = 0xFFFFFFFEu;
    const auto b = pack(s);
    ASSERT_EQ(b.size(), kStateBytes);
    const FillState t = unpack(b.data(), b.size());
    EXPECT_EQ(t.shot_id, s.shot_id);
    EXPECT_EQ(t.prompt, s.prompt);
    EXPECT_EQ(t.origin, -12);
    EXPECT_EQ(t.first, 3);
    EXPECT_EQ(t.count, 40);
    EXPECT_EQ(t.take, 2);
    EXPECT_EQ(t.shown, 0xFFFFFFFEu);
    EXPECT_EQ(pack(t), b);
    EXPECT_EQ(unpack(b.data(), b.size() - 1).shot_id, "");   // cut short
    EXPECT_EQ(unpack(nullptr, 0).prompt, "");
    auto bad = b;
    bad[0] = 'X';
    EXPECT_EQ(unpack(bad.data(), bad.size()).shot_id, "");
    bad = b;
    bad[8] = '/';   // a damaged id must not name a folder
    EXPECT_EQ(unpack(bad.data(), bad.size()).shot_id, "");
    bad = b;
    for (int k = 0; k < 4; ++k) bad[8 + 16 + 20 + std::size_t(k)] = 0xFF;   // a prompt length past the end
    EXPECT_LE(unpack(bad.data(), bad.size()).prompt.size(), kMaxPrompt);
}

TEST_F(AdobeFill, APromptIsOneLineCutAtAWholeCharacter) {
    EXPECT_EQ(trim_prompt("  clouds\r\n over\tthe sea  "), "clouds over the sea");
    std::string longest;
    while (longest.size() < kMaxPrompt - 1) longest += 'a';
    const std::string cut = trim_prompt(longest + "\xC3\xA9");   // two bytes where one fits
    EXPECT_EQ(cut, longest);
}

TEST_F(AdobeFill, TheHostsTimesBecomeFrames) {
    EXPECT_EQ(frame_at(0, 1001), 0);
    EXPECT_EQ(frame_at(1001 * 7, 1001), 7);
    EXPECT_EQ(frame_at(1001 * 7 + 3, 1001), 7);    // a layer that starts between two frames
    EXPECT_EQ(frame_at(-1001 * 2, 1001), -2);
    EXPECT_EQ(frame_at(1001 * 5, -1001), 5);       // a reversed layer's step
    EXPECT_EQ(frame_at(50, 0), 0);
    for (int k = -5; k < 5; ++k) EXPECT_EQ(frame_at(100 * k + 50, 100), frame_at(50, 100) + k) << k;   // half a frame off: still one each

    const Clip a = layer_clip(1.0, 3.0, 1.0 / 24, 30);
    EXPECT_EQ(a.first, 24);
    EXPECT_EQ(a.last, 71);
    const Clip b = layer_clip(3.0, 1.0, 1.0 / 24, 30);   // reversed
    EXPECT_EQ(b.first, 24);
    EXPECT_EQ(b.last, 71);
    EXPECT_EQ(layer_clip(0.0, 0.0, 0.0, 9).first, 9);

    const Clip known = timeline_clip(50, 100, 20);       // Premiere: 20 frames into a clip of 100
    EXPECT_EQ(known.first, 30);
    EXPECT_EQ(known.last, 129);
    const Clip unknown = timeline_clip(50, 100, -1);     // from the playhead
    EXPECT_EQ(unknown.first, 50);
    EXPECT_EQ(unknown.last, 149);
    EXPECT_EQ(timeline_clip(50, 100, 100).first, 50);    // a playhead outside the clip: not believed
}

TEST_F(AdobeFill, OnePressIsOnePressAndAResetIsNone) {
    PressFilter f;
    EXPECT_TRUE(f.accept(10.0));
    f.done(12.0);                       // a window was open for two seconds
    EXPECT_FALSE(f.accept(12.01));      // Premiere's second message
    f.done(12.01);
    for (int i = 0; i < 8; ++i) {       // After Effects' Reset: every control in turn
        EXPECT_FALSE(f.accept(12.01 + 0.05 * (i + 1)));
        f.done(12.01 + 0.05 * (i + 1));
    }
    EXPECT_TRUE(f.accept(13.0));
}

TEST_F(AdobeFill, AdobeUsesOnePromptWriterEvenForAnImmediateRender) {
    EXPECT_FALSE(fill_settings(p_, st_, "After Effects", 100, true).prefetch_prompt);
    EXPECT_FALSE(fill_settings(p_, st_, "Premiere Pro", 100, true).prefetch_prompt);
    EXPECT_TRUE(rudra_ofx::Settings{}.prefetch_prompt);
}

TEST_F(AdobeFill, GenerateCollectsTheClipDrawsItAndShowsTheStoredFill) {
    draw(100, argb());
    const std::vector<float> plain = out_;
    st_.prompt = "bright sky";
    const Pressed r = hit(Press::generate);
    EXPECT_TRUE(r.state);
    EXPECT_TRUE(r.turn_on);
    EXPECT_TRUE(ui_.said.empty()) << ui_.said.front();
    EXPECT_EQ(st_.shot_id.size(), 16u);
    EXPECT_EQ(st_.origin, 100);
    EXPECT_EQ(st_.first, 1);
    EXPECT_EQ(st_.count, 3);
    EXPECT_EQ(state(), "collecting");
    EXPECT_EQ(ui_.shown, 1);
    EXPECT_FALSE(ui_.poll().ended);

    auto o = draw(100, argb());
    EXPECT_EQ(o.guide, "RUDRA AI fill: 1 of 3 frames in. To send the rest, preview the whole layer once with Resolution at Full; the fill "
                       "starts when all are in.");
    EXPECT_NEAR(ui_.poll().fraction, 1.0 / 3, 1e-9);
    o = draw(101, argb(0.02f), false);   // Resolution at Half
    EXPECT_NE(o.guide.find("came at a reduced size"), std::string::npos) << o.guide;
    EXPECT_NEAR(ui_.poll().fraction, 1.0 / 3, 1e-9);
    o = draw(99, argb());                // before the clip's in point: frame 0 of it
    EXPECT_NE(o.guide.find("Frame 0 is not one of them: play frames 1 to 3"), std::string::npos) << o.guide;
    draw(102, argb(0.04f));              // out of order, as Premiere may
    draw(101, argb(0.02f));
    ASSERT_TRUE(wait_for("done")) << state();
    EXPECT_TRUE(ui_.poll().ended);
    EXPECT_EQ(ui_.poll().fraction, 1.0);

    o = draw(100, argb());
    EXPECT_EQ(o.guide, "");
    for (std::size_t i = 0; i < plain.size(); ++i) ASSERT_NEAR(out_[i], plain[i], std::max(1e-3f, std::fabs(plain[i]) * 2e-3f)) << i;

    // Cached: Generate again collects nothing, another instance of the program finds it, another setting does not.
    hit(Press::generate);
    EXPECT_EQ(state(), "done");
    const auto saved = pack(st_);
    st_ = unpack(saved.data(), saved.size());
    EXPECT_EQ(state(), "done");
    p_.seed = 4;
    EXPECT_EQ(state(), "none");
    EXPECT_NE(draw(100, argb()).guide.find("out of date"), std::string::npos);
    p_.seed = 0;
    p_.alpha = 2;   // what AI drew: the stand-in drew nothing
    draw(100, argb());
    EXPECT_EQ(out_[0], 0.0f);
}

TEST_F(AdobeFill, PremiereIsToldToRenderTheClipAsItsPlaybackSkipsFrames) {
    host_ = "Premiere Pro";
    p_.ai_fill = true;
    EXPECT_EQ(draw(100, argb()).guide, "RUDRA AI fill: press Generate, then render the clip once (Sequence > Render In to Out).");
    hit(Press::generate);
    EXPECT_NE(draw(101, argb()).guide.find("1 of 3 frames in. To send the rest, render the clip once"), std::string::npos);
}

TEST_F(AdobeFill, FromAndToCountFromTheClipsFirstFrame) {
    p_.from = 2, p_.to = 3;
    hit(Press::generate);
    EXPECT_EQ(st_.first, 2);
    EXPECT_EQ(st_.count, 2);
    EXPECT_NE(draw(100, argb()).guide.find("Frame 1 is not one of them: play frames 2 to 3"), std::string::npos);
    draw(101, argb());
    draw(102, argb());
    EXPECT_TRUE(wait_for("done"));
    p_.from = 3, p_.to = 2;
    hit(Press::generate);
    ASSERT_EQ(ui_.said.size(), 1u);
    EXPECT_NE(ui_.said[0].find("is before From frame (3)"), std::string::npos) << ui_.said[0];
    p_.from = 9, p_.to = 0;
    hit(Press::generate);
    EXPECT_NE(ui_.said.back().find("after the clip's last frame (3)"), std::string::npos) << ui_.said.back();
    p_.from = 1, p_.to = 900;   // past the end: the clip's last
    hit(Press::generate);
    EXPECT_EQ(st_.count, 3);
}

TEST_F(AdobeFill, CancelWorksWhileCollectingAndFromTheProgressWindowWhileDrawing) {
    hit(Press::generate);
    draw(100, argb());
    const std::uint32_t before = st_.shown;
    EXPECT_TRUE(hit(Press::cancel).state);
    EXPECT_NE(st_.shown, before);
    EXPECT_EQ(state(), "none");
    draw(101, argb());
    hit(Press::generate);                        // the frame stored before is kept, the one after Cancel was not taken
    EXPECT_NEAR(ui_.poll().fraction, 1.0 / 3, 1e-9);
    set_env("RUDRA_OFX_FAKE_JOB", "slow");
    draw(101, argb());
    draw(102, argb());
    ASSERT_TRUE(wait_for("running"));
    EXPECT_FALSE(ui_.poll().ended);
    EXPECT_EQ(ui_.cancel(), "");
    bool asked = false;                          // the job's cancel file, which ofx_job.py stops at
    for (const auto& e : fs::recursive_directory_iterator(root_ / "store")) asked |= e.path().filename() == "cancel";
    EXPECT_TRUE(asked);
    for (int i = 0; i < 200 && fill::fill_running(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

TEST_F(AdobeFill, APictureChangedUnderAReadyFillIsDrawnAnewByGenerate) {
    clip_ = {0, 0, 0};
    hit(Press::generate);
    draw(0, argb());
    ASSERT_TRUE(wait_for("done"));
    const FillState first = st_;
    const auto o = draw(0, argb(0.15f));         // a grade moved above RUDRA, or this is a copy on another clip
    EXPECT_NE(o.guide.find("the picture coming into the effect has changed since Generate"), std::string::npos) << o.guide;
    hit(Press::generate);
    EXPECT_EQ(st_.take, 1);
    EXPECT_EQ(state(), "collecting");
    draw(0, argb(0.15f));
    ASSERT_TRUE(wait_for("done"));
    EXPECT_EQ(draw(0, argb(0.15f)).guide, "");
    st_ = first;                                 // undone: the first fill is still there
    EXPECT_EQ(state(), "done");
    EXPECT_EQ(draw(0, argb()).guide, "");
}

TEST_F(AdobeFill, TwoPiecesOfOneClipHaveAFillEach) {
    clip_ = {0, 1, 0};
    hit(Press::generate);
    draw(0, argb());
    draw(1, argb(0.02f));
    ASSERT_TRUE(wait_for("done"));
    const FillState left = st_;                  // cut in two: the right half keeps the parameters, and is as long
    clip_ = {2, 3, 2};
    hit(Press::generate);
    EXPECT_EQ(st_.shot_id, left.shot_id);
    EXPECT_EQ(state(), "collecting");
    st_ = left;
    EXPECT_EQ(state(), "done");
}

TEST_F(AdobeFill, GenerateSaysWhyItCannotStart) {
    std::ofstream(root_ / "bare.json") << "{}";
    set_env("RUDRA_OFX_ENGINE_CONFIG", (root_ / "bare.json").string());
    EXPECT_TRUE(hit(Press::generate).state);
    ASSERT_EQ(ui_.said.size(), 1u);
    EXPECT_NE(ui_.said[0].find("After Effects and Premiere Pro"), std::string::npos) << ui_.said[0];
    EXPECT_EQ(ui_.shown, 0);
    EXPECT_NE(draw(100, argb()).guide.find("Generate did not start"), std::string::npos);
}

TEST_F(AdobeFill, APictureThatClipsUnderWhiteIsRefusedAsInTheOfxPlugIn) {
    hit(Press::ai_fill);
    auto px = argb();
    for (std::size_t i = 0; i < px.size(); ++i)
        if (i % 4) px[i] *= 195.0f / 255.0f;
    draw(100, px);
    hit(Press::generate);
    ASSERT_EQ(ui_.said.size(), 1u);
    EXPECT_NE(ui_.said[0].find("stop flat at code 195"), std::string::npos) << ui_.said[0];
    EXPECT_NE(ui_.said[0].find("In After Effects"), std::string::npos) << ui_.said[0];
}

TEST_F(AdobeFill, ThePromptIsEditedAndSuggestedFromTheFrameLastDrawn) {
    ui_.typed = " overcast\r\nsky ";
    EXPECT_TRUE(hit(Press::prompt).state);
    EXPECT_EQ(st_.prompt, "overcast sky");
    EXPECT_FALSE(hit(Press::prompt).state);      // the same text again
    ui_.ok = false, ui_.typed = "no";
    EXPECT_FALSE(hit(Press::prompt).state);
    EXPECT_EQ(st_.prompt, "overcast sky");
    ui_.ok = true, ui_.typed.clear();
    EXPECT_TRUE(hit(Press::suggest).state);      // nothing drawn yet: said, and drawn again
    EXPECT_NE(ui_.said.back().find("Press Suggest prompt again"), std::string::npos);
    draw(100, argb());
    EXPECT_TRUE(hit(Press::suggest).state);
    EXPECT_EQ(ui_.offered, "bright hazy sky, stand-in");
    EXPECT_NE(ui_.note.find("Suggested from frame 1: From this shot"), std::string::npos) << ui_.note;
    EXPECT_NE(ui_.note.find("Overcast sky"), std::string::npos) << ui_.note;
    EXPECT_EQ(st_.prompt, "bright hazy sky, stand-in");
    EXPECT_EQ(ui_.closed, 1);
}

TEST_F(AdobeFill, ClearAsksFirstAndForgetsTheFrames) {
    hit(Press::clear);
    EXPECT_NE(ui_.said.back().find("nothing is stored"), std::string::npos);
    hit(Press::generate);
    draw(100, argb());
    ui_.sure = false;
    EXPECT_FALSE(hit(Press::clear).state);
    EXPECT_TRUE(fs::is_directory(root_ / "store" / st_.shot_id));
    ui_.sure = true;
    EXPECT_TRUE(hit(Press::clear).state);
    EXPECT_FALSE(fs::exists(root_ / "store" / st_.shot_id));
    EXPECT_EQ(st_.count, 0);
}

TEST_F(AdobeFill, TheHostsFrameCacheIsToldWhenAFrameIsNoLongerWhatItWas) {
    const auto token = [&] { return cache_token(fill_settings(p_, st_, host_, 100, true)); };
    EXPECT_EQ(token(), "off");        // never empty: After Effects wants something at every frame
    std::set<std::uint32_t> shown;
    for (int i = 0; i < 5; ++i) {   // each Generate: frames the host has not held before
        hit(Press::generate);
        shown.insert(st_.shown);
    }
    EXPECT_EQ(shown.size(), 5u);
    const std::string collecting = token();
    draw(100, argb());
    EXPECT_EQ(token(), collecting);   // each frame collected does not throw the others away
    draw(101, argb());
    draw(102, argb());
    ASSERT_TRUE(wait_for("done"));
    EXPECT_NE(token(), collecting);
}

// Explicit local integration run only. Use an isolated store and a configured model.
TEST(AdobeModel, DISABLED_ColdPromptAndCache) {
    const char* root = std::getenv("RUDRA_OFX_FILL_ROOT");
    ASSERT_TRUE(root && *root && !fs::exists(root));
    ASSERT_NE(std::getenv("RUDRA_OFX_ENGINE_CONFIG"), nullptr);
    constexpr int w = 320, h = 192;
    std::vector<float> px(w * h * 4), out(px.size());
    for (int i = 0; i < w * h; ++i) {
        px[i * 4] = 1;
        float v = i / w < 70 && i % w > 100 && i % w < 210 ? 1.f : (50 + i % w / 2) / 255.f;
        for (int c = 1; c <= 3; ++c) px[i * 4 + c] = v;
    }
    Params p;
    FillState st;
    FakeUi ui;
    const Clip clip{100, 100, 100};
    const std::string host = "After Effects";
    auto render = [&] {
        return render_fill(p, st, host, 100, true, Image{Layout::argb32f, px.data(), w*16, w, h},
                           Image{Layout::argb32f, out.data(), w*16, w, h});
    };
    ASSERT_EQ(render().error, "");
    const auto plain = out;
    st.prompt = "bright sky";
    auto result = press(Press::generate, p, st, host, clip, ui.ui());
    ASSERT_TRUE(ui.said.empty()) << ui.said.front();
    ASSERT_TRUE(result.turn_on);
    p.ai_fill = true;
    ASSERT_EQ(render().error, "");
    auto settings = fill_settings(p, st, host, 100, true);
    for (int i = 0; i < 420; ++i) {
        auto state = rudra_ofx::ai_progress(settings).state;
        if (state == "done" || state == "failed") break;
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    ASSERT_EQ(rudra_ofx::ai_progress(settings).state, "done") << rudra_ofx::ai_status(settings);
    auto cached = render();
    ASSERT_EQ(cached.error, "");
    ASSERT_TRUE(cached.guide.empty()) << cached.guide;
    EXPECT_NE(plain, out);
    const auto filled = out;
    const auto saved = pack(st);
    st = unpack(saved.data(), saved.size());
    ASSERT_EQ(render().error, "");
    EXPECT_EQ(filled, out);
}
